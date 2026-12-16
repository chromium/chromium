// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "chrome/browser/ui/cocoa/applescript/tab_applescript.h"

#include <optional>
#include <string>

#include "base/apple/foundation_util.h"
#include "base/check.h"
#include "base/files/file_path.h"
#include "base/functional/bind.h"
#include "base/memory/raw_ref.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "base/notreached.h"
#include "base/strings/sys_string_conversions.h"
#include "chrome/browser/devtools/devtools_window.h"
#include "chrome/browser/devtools/features.h"
#include "chrome/browser/media/webrtc/media_capture_devices_dispatcher.h"
#include "chrome/browser/media/webrtc/media_stream_capture_indicator.h"
#include "chrome/browser/printing/print_view_manager.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/tab_list/tab_list_interface.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/cocoa/applescript/apple_event_util.h"
#include "chrome/browser/ui/cocoa/applescript/error_applescript.h"
#import "chrome/browser/ui/cocoa/applescript/window_applescript.h"
#include "chrome/browser/ui/tabs/tab_enums.h"
#include "chrome/browser/ui/tabs/tab_muted_utils.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/common/chrome_isolated_world_ids.h"
#include "chrome/common/url_constants.h"
#include "components/sessions/content/session_tab_helper.h"
#include "components/sessions/core/session_id.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_entry.h"
#include "content/public/browser/reload_type.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_view_host.h"
#include "content/public/browser/save_page_type.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_delegate.h"
#include "ui/base/mojom/window_open_disposition.mojom-shared.h"
#include "ui/base/page_transition_types.h"
#include "url/gurl.h"

using content::NavigationController;
using content::NavigationEntry;
using content::OpenURLParams;
using content::Referrer;
using content::RenderFrameHost;
using content::RenderViewHost;
using content::WebContents;

namespace {

struct TabStripLocation {
  const raw_ref<BrowserWindowInterface> browser;
  const raw_ref<TabStripModel> tab_strip;
  const int index;
};

std::optional<TabStripLocation> FindTabStripLocation(
    content::WebContents* web_contents) {
  if (!web_contents || web_contents->IsBeingDestroyed()) {
    return std::nullopt;
  }
  tabs::TabInterface* tab =
      tabs::TabInterface::MaybeGetFromContents(web_contents);
  if (!tab) {
    return std::nullopt;
  }
  BrowserWindowInterface* browser = tab->GetBrowserWindowInterface();
  if (!browser) {
    return std::nullopt;
  }
  TabStripModel* tab_strip = browser->GetTabStripModel();
  if (!tab_strip) {
    return std::nullopt;
  }
  int index = tab_strip->GetIndexOfTab(tab);
  if (index == TabStripModel::kNoTab) {
    return std::nullopt;
  }
  return TabStripLocation{raw_ref(*browser), raw_ref(*tab_strip), index};
}

}  // namespace

@interface TabAppleScript ()

// Contains the temporary URL when a user creates a new folder/item with the URL
// specified like:
//
//   make new tab with properties {URL:"http://google.com"}
@property(nonatomic, copy) NSString* tempURL;

@property(readonly) Profile* profile;

@property(readonly, getter=isJavaScriptEnabled) BOOL javaScriptEnabled;

@end

@implementation TabAppleScript {
  // A note about lifetimes: It's not expected that this object will ever be
  // deleted behind the back of this class. AppleScript does not hold onto
  // objects between script runs; it will retain the object specifier, and if
  // needed again, AppleScript will re-iterate over the objects, and look for
  // the specified object. However, there's no hard guarantee that a race
  // couldn't be made to happen, and in tests things are torn down at odd times,
  // so it's best to use a real weak pointer.
  base::WeakPtr<content::WebContents> _webContents;

  // Contains the temporary mute state when a user creates a new tab with the
  // muted property specified like:
  //
  //   make new tab with properties {muted:true}
  std::optional<bool> _tempMuted;

  // Contains the temporary pinned state when a user creates a new tab with the
  // pinned property specified like:
  //
  //   make new tab with properties {pinned:true}
  std::optional<bool> _tempPinned;
}

@synthesize tempURL = _tempURL;

- (Profile*)profile {
  return Profile::FromBrowserContext(_webContents->GetBrowserContext());
}

- (BOOL)isJavaScriptEnabled {
  if (!_webContents) {
    return false;
  }

  return AppleScript::IsJavaScriptEnabledForProfile(self.profile);
}

- (instancetype)init {
  if ((self = [super init])) {
    // Holds the SessionID that the new tab is going to get.
    SessionID::id_type futureSessionIDOfTab = SessionID::NewUnique().id() + 1;
    self.uniqueID = [NSString stringWithFormat:@"%d", futureSessionIDOfTab];
  }
  return self;
}

- (instancetype)initWithWebContents:(content::WebContents*)webContents {
  if (!webContents) {
    return nil;
  }

  if ((self = [super init])) {
    _webContents = webContents->GetWeakPtr();

    sessions::SessionTabHelper* session_tab_helper =
        sessions::SessionTabHelper::FromWebContents(webContents);
    self.uniqueID = [NSString
        stringWithFormat:@"%d", session_tab_helper->session_id().id()];
  }
  return self;
}

- (void)setWebContents:(content::WebContents*)webContents {
  CHECK(webContents, base::NotFatalUntil::M162);
  _webContents = webContents->GetWeakPtr();

  sessions::SessionTabHelper* session_tab_helper =
      sessions::SessionTabHelper::FromWebContents(webContents);
  self.uniqueID =
      [NSString stringWithFormat:@"%d", session_tab_helper->session_id().id()];

  // Apply any deferred pinned and mute state before navigating to `tempURL` so
  // the tab is already pinned/muted before the page loads. If
  // `WindowAppleScript` already inserted the tab pinned, applying `_tempPinned`
  // here is a no-op.
  if (_tempPinned.has_value()) {
    BOOL tempPinned = *_tempPinned;
    _tempPinned.reset();
    self.pinned = tempPinned;
  }

  if (_tempMuted.has_value()) {
    BOOL tempMuted = *_tempMuted;
    _tempMuted.reset();
    self.muted = tempMuted;
  }

  if (self.tempURL) {
    self.URL = self.tempURL;
  }
}

- (content::WebContents*)webContents {
  return _webContents.get();
}

- (BOOL)pendingPinned {
  return !_webContents && _tempPinned.value_or(false);
}

- (NSString*)URL {
  if (!_webContents) {
    return nil;
  }

  NavigationEntry* entry = _webContents->GetController().GetActiveEntry();
  if (!entry) {
    return nil;
  }
  const GURL& url = entry->GetVirtualURL();
  return base::SysUTF8ToNSString(url.spec());
}

- (void)setURL:(NSString*)url {
  // If a scripter sets a URL before `_webContents` is set, save it at a
  // temporary location. Once they're set, -setURL: will be call again with the
  // temporary URL.
  if (!_webContents) {
    self.tempURL = url;
    return;
  }

  GURL gurl(base::SysNSStringToUTF8(url));
  if (!self.javaScriptEnabled && gurl.SchemeIs(url::kJavaScriptScheme)) {
    AppleScript::SetError(AppleScript::Error::kJavaScriptUnsupported);
    return;
  }

  // Check if the URL is valid; if not, then attempting to open it will trip
  // a fatal check in navigation.
  if (!gurl.is_valid()) {
    AppleScript::SetError(AppleScript::Error::kInvalidURL);
    return;
  }

  NavigationEntry* entry = _webContents->GetController().GetActiveEntry();
  if (!entry) {
    return;
  }

  _webContents->OpenURL(OpenURLParams::CreateBrowserInitiated(
                            gurl, ui::mojom::WindowOpenDisposition::kCurrentTab,
                            ui::PAGE_TRANSITION_TYPED),
                        /*navigation_handle_callback=*/{});
}

- (NSString*)title {
  if (!_webContents) {
    return nil;
  }

  NavigationEntry* entry = _webContents->GetController().GetActiveEntry();
  if (!entry) {
    return nil;
  }

  std::u16string title = entry ? entry->GetTitle() : std::u16string();
  return base::SysUTF16ToNSString(title);
}

- (BOOL)loading {
  if (!_webContents) {
    return NO;
  }

  return _webContents->IsLoading();
}

- (BOOL)playingAudio {
  if (!_webContents) {
    return NO;
  }

  return _webContents->IsCurrentlyAudible();
}

- (BOOL)muted {
  if (!_webContents) {
    return NO;
  }

  return _webContents->IsAudioMuted();
}

- (void)setMuted:(BOOL)muted {
  // If a scripter sets `muted` before `_webContents` is set (for example, via
  // `make new tab with properties {muted:true}`), save it temporarily and apply
  // it once `_webContents` is attached.
  if (!_webContents) {
    _tempMuted = muted;
    return;
  }

  SetTabAudioMuted(_webContents.get(), muted, TabMutedReason::kAppleScript,
                   std::string());
}

- (BOOL)pinned {
  std::optional<TabStripLocation> location =
      FindTabStripLocation(_webContents.get());
  if (!location) {
    return NO;
  }

  return location->tab_strip->IsTabPinned(location->index);
}

- (void)setPinned:(BOOL)pinned {
  // If a scripter sets `pinned` before `_webContents` is set (for example, via
  // `make new tab with properties {pinned:true}`), save it temporarily and
  // apply it once `_webContents` is attached.
  if (!_webContents) {
    _tempPinned = pinned;
    return;
  }

  std::optional<TabStripLocation> location =
      FindTabStripLocation(_webContents.get());
  if (!location) {
    return;
  }

  // Only normal tabbed browser windows support user-pinnable tabs (popups and
  // Document Picture-in-Picture windows have no tab strip, and web app windows
  // use pinned state internally for their home tab).
  if (location->browser->GetType() != BrowserWindowInterface::TYPE_NORMAL) {
    return;
  }

  const bool shouldPin = pinned;
  if (location->tab_strip->IsTabPinned(location->index) == shouldPin) {
    return;
  }

  // Don't mutate the tab strip while a drag session is active in this profile.
  if (!TabListInterface::CanEditTabList(*location->browser->GetProfile())) {
    return;
  }

  location->tab_strip->SetTabPinned(location->index, shouldPin);
}

- (BOOL)sharingAudio {
  if (!_webContents) {
    return NO;
  }

  scoped_refptr<MediaStreamCaptureIndicator> indicator =
      MediaCaptureDevicesDispatcher::GetInstance()
          ->GetMediaStreamCaptureIndicator();
  return indicator->IsCapturingAudio(_webContents.get());
}

- (BOOL)sharingVideo {
  if (!_webContents) {
    return NO;
  }

  scoped_refptr<MediaStreamCaptureIndicator> indicator =
      MediaCaptureDevicesDispatcher::GetInstance()
          ->GetMediaStreamCaptureIndicator();
  return indicator->IsCapturingVideo(_webContents.get());
}

- (BOOL)sharingScreen {
  if (!_webContents) {
    return NO;
  }

  scoped_refptr<MediaStreamCaptureIndicator> indicator =
      MediaCaptureDevicesDispatcher::GetInstance()
          ->GetMediaStreamCaptureIndicator();
  content::WebContents* webContents = _webContents.get();
  // Intentionally check `IsCapturingTab` rather than `IsBeingMirrored`: this
  // property identifies the tab actively sharing a screen, window, or tab
  // (e.g., a video call presenting a tab), not a tab passively being mirrored
  // or cast.
  return indicator->IsCapturingDisplay(webContents) ||
         indicator->IsCapturingWindow(webContents) ||
         indicator->IsCapturingTab(webContents);
}

- (NSNumber*)index {
  std::optional<TabStripLocation> location =
      FindTabStripLocation(_webContents.get());
  if (!location) {
    return nil;
  }

  // Note: AppleScript is 1-based, that is lists begin with index 1.
  return @(location->index + 1);
}

- (WindowAppleScript*)window {
  std::optional<TabStripLocation> location =
      FindTabStripLocation(_webContents.get());
  if (!location) {
    return nil;
  }

  return [[WindowAppleScript alloc] initWithBrowser:&location->browser.get()];
}

- (void)handlesUndoScriptCommand:(NSScriptCommand*)command {
  if (!_webContents) {
    return;
  }

  _webContents->Undo();
}

- (void)handlesRedoScriptCommand:(NSScriptCommand*)command {
  if (!_webContents) {
    return;
  }

  _webContents->Redo();
}

- (void)handlesCutScriptCommand:(NSScriptCommand*)command {
  if (!_webContents) {
    return;
  }

  _webContents->Cut();
}

- (void)handlesCopyScriptCommand:(NSScriptCommand*)command {
  if (!_webContents) {
    return;
  }

  _webContents->Copy();
}

- (void)handlesPasteScriptCommand:(NSScriptCommand*)command {
  if (!_webContents) {
    return;
  }

  _webContents->Paste();
}

- (void)handlesSelectAllScriptCommand:(NSScriptCommand*)command {
  if (!_webContents) {
    return;
  }

  _webContents->SelectAll();
}

- (void)handlesGoBackScriptCommand:(NSScriptCommand*)command {
  if (!_webContents) {
    return;
  }

  NavigationController& navigationController = _webContents->GetController();
  if (navigationController.CanGoBack()) {
    navigationController.GoBack();
  }
}

- (void)handlesGoForwardScriptCommand:(NSScriptCommand*)command {
  if (!_webContents) {
    return;
  }

  NavigationController& navigationController = _webContents->GetController();
  if (navigationController.CanGoForward()) {
    navigationController.GoForward();
  }
}

- (void)handlesReloadScriptCommand:(NSScriptCommand*)command {
  if (!_webContents) {
    return;
  }

  NSNumber* ignoringCache = base::apple::ObjCCast<NSNumber>(
      command.evaluatedArguments[@"ignoringCache"]);
  content::ReloadType reloadType = ignoringCache.boolValue
                                       ? content::ReloadType::BYPASSING_CACHE
                                       : content::ReloadType::NORMAL;

  NavigationController& navigationController = _webContents->GetController();
  navigationController.Reload(reloadType, /*check_for_repost=*/true);
}

- (void)handlesStopScriptCommand:(NSScriptCommand*)command {
  if (!_webContents) {
    return;
  }

  _webContents->Stop();
}

- (void)handlesPrintScriptCommand:(NSScriptCommand*)command {
  if (!_webContents) {
    return;
  }

  bool initiated =
      printing::PrintViewManager::FromWebContents(_webContents.get())
          ->PrintNow(_webContents->GetPrimaryMainFrame());
  if (!initiated) {
    AppleScript::SetError(AppleScript::Error::kInitiatePrinting);
  }
}

- (void)handlesSaveScriptCommand:(NSScriptCommand*)command {
  if (!_webContents) {
    return;
  }

  NSDictionary* dictionary = command.evaluatedArguments;

  NSURL* fileURL = dictionary[@"File"];
  // Scripter has not specified the location at which to save, so we prompt for
  // it.
  if (!fileURL) {
    _webContents->OnSavePage();
    return;
  }

  base::FilePath mainFile = base::apple::NSURLToFilePath(fileURL);
  // We create a directory path at the folder within which the file exists.
  // Eg.    if main_file = '/Users/Foo/Documents/Google.html'
  // then directory_path = '/Users/Foo/Documents/Google_files/'.
  base::FilePath directoryPath = mainFile.RemoveExtension();
  directoryPath = directoryPath.InsertBeforeExtension(std::string("_files/"));

  NSString* saveType = dictionary[@"FileType"];

  content::SavePageType savePageType = content::SAVE_PAGE_TYPE_AS_COMPLETE_HTML;
  if (saveType) {
    if ([saveType isEqualToString:@"only html"]) {
      savePageType = content::SAVE_PAGE_TYPE_AS_ONLY_HTML;
    } else if ([saveType isEqualToString:@"complete html"]) {
      savePageType = content::SAVE_PAGE_TYPE_AS_COMPLETE_HTML;
    } else if ([saveType isEqualToString:@"single file"]) {
      savePageType = content::SAVE_PAGE_TYPE_AS_MHTML;
    } else {
      AppleScript::SetError(AppleScript::Error::kInvalidSaveType);
      return;
    }
  }

  _webContents->SavePage(mainFile, directoryPath, savePageType);
}

- (void)handlesCloseScriptCommand:(NSScriptCommand*)command {
  if (!_webContents) {
    return;
  }

  _webContents->GetDelegate()->CloseContents(_webContents.get());
}

- (void)handlesViewSourceScriptCommand:(NSScriptCommand*)command {
  if (!_webContents) {
    return;
  }

  if (!DevToolsWindow::AllowDevToolsFor(self.profile, _webContents.get())) {
    AppleScript::SetError(AppleScript::Error::kDevToolsUnsupported);
    return;
  }

  _webContents->GetPrimaryMainFrame()->ViewSource();
}

- (id)handlesExecuteJavascriptScriptCommand:(NSScriptCommand*)command {
  if (!_webContents) {
    return nil;
  }

  if (!self.javaScriptEnabled) {
    AppleScript::SetError(AppleScript::Error::kJavaScriptUnsupported);
    return nil;
  }

  if (!DevToolsWindow::AllowDevToolsFor(self.profile, _webContents.get())) {
    AppleScript::SetError(AppleScript::Error::kDevToolsUnsupported);
    return nil;
  }

  content::RenderFrameHost* frame = _webContents->GetPrimaryMainFrame();
  if (!frame) {
    return nil;
  }

  NSAppleEventManagerSuspensionID suspensionID =
      [NSAppleEventManager.sharedAppleEventManager suspendCurrentAppleEvent];
  content::RenderFrameHost::JavaScriptResultCallback callback = base::BindOnce(
      [](NSAppleEventManagerSuspensionID suspensionID,
         base::Value resultValue) {
        NSAppleEventDescriptor* resultDescriptor =
            AppleScript::ValueToAppleEventDescriptor(resultValue);

        NSAppleEventManager* manager =
            NSAppleEventManager.sharedAppleEventManager;
        NSAppleEventDescriptor* replyEvent =
            [manager replyAppleEventForSuspensionID:suspensionID];
        [replyEvent setParamDescriptor:resultDescriptor
                            forKeyword:keyDirectObject];
        [manager resumeWithSuspensionID:suspensionID];
      },
      suspensionID);

  std::u16string script =
      base::SysNSStringToUTF16(command.evaluatedArguments[@"javascript"]);
  frame->ExecuteJavaScriptInIsolatedWorld(script, std::move(callback),
                                          ISOLATED_WORLD_ID_APPLESCRIPT);

  return nil;
}

@end
