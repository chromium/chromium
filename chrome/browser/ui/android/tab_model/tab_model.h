// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_ANDROID_TAB_MODEL_TAB_MODEL_H_
#define CHROME_BROWSER_UI_ANDROID_TAB_MODEL_TAB_MODEL_H_

#include <memory>
#include <optional>

#include "base/memory/raw_ptr.h"
#include "build/android_buildflags.h"
#include "chrome/browser/flags/android/chrome_session_state.h"
#include "chrome/browser/tab_list/tab_list_interface.h"
#include "chrome/browser/tabmodel/jni_headers/TabModel_shared_jni.h"
#include "chrome/browser/ui/android/tab_model/android_live_tab_context.h"
#include "components/sessions/core/session_id.h"
#include "components/sync_sessions/synced_window_delegate.h"
#include "third_party/jni_zero/jni_zero.h"
#include "third_party/jni_zero/system_jni_unchecked_exceptions/ByteBuffer_shared_jni.h"
#include "ui/base/unowned_user_data/scoped_unowned_user_data.h"

struct NavigateParams;

namespace content {
class WebContents;
}

namespace sync_sessions {
class SyncedWindowDelegate;
}

namespace tabs {
class TabStripCollection;
}

namespace tabs_api {
class AndroidTabStripModelAdapter;
}

class Profile;
class SyncedWindowDelegateAndroid;
class TabAndroid;
class TabModelObserver;

// Abstract representation of a Tab Model for Android.  Since Android does
// not use Browser/BrowserList, this is required to allow Chrome to interact
// with Android's Tabs and Tab Model.
class TabModel : public TabListInterface {
 public:
  // LINT.IfChange(kInvalidIndex)
  // Keep this in sync with
  // chrome/browser/tabmodel/android/java/src/org/chromium/chrome/browser/tabmodel/TabList.java
  static constexpr int kInvalidIndex = -1;
  // LINT.ThenChange(//chrome/browser/tabmodel/android/java/src/org/chromium/chrome/browser/tabmodel/TabList.java:INVALID_TAB_INDEX)

  // GENERATED_JAVA_ENUM_PACKAGE: org.chromium.chrome.browser.tabmodel
  enum class TabModelType : uint8_t {
    // A standard tab model that contains tabs from a profile.
    kStandard,
    // An empty tab model that contains no tabs.
    kEmpty,
    // A tab model that contains archived tabs from the regular profile. These
    // tabs will never have a WebContents unless restored to another tab model.
    kArchived,
    // Similar to a standard tab model, but used for a set of tabs that are not
    // associated with any open window. Tabs in this model are dormant (never
    // instantiate a WebContents and cannot be navigated), and this model is
    // intended to become strictly read-only in the future. If the window
    // associated with this tab model is opened the headless tab model will be
    // destroyed and the tabs will be re-created in a standard tab model.
    kHeadless,
  };

  // LINT.IfChange(TabLaunchType)
  // Various ways tabs can be launched.
  // Values must be numbered from 0 and can't have gaps.
  // This enum is used to back a histogram, entries should not be renumbered or
  // reused.
  // GENERATED_JAVA_ENUM_PACKAGE: org.chromium.chrome.browser.tab
  enum class TabLaunchType {
    // Opened from a link. Sets up a relationship between the newly created tab
    // and its parent.
    FROM_LINK,
    // Opened by an external app.
    FROM_EXTERNAL_APP,
    // Catch-all for Tabs opened by Chrome UI not covered by more specific
    // TabLaunchTypes.
    // Examples include:
    // - Tabs created by the options menu.
    // - Tabs created via the New Tab button in the tab stack overview.
    // - Tabs created via Push Notifications.
    // - Tabs opened via a keyboard shortcut.
    FROM_CHROME_UI,
    // Opened during the restoration process on startup or when merging two
    // instances of Chrome in Android N+ multi-instance mode.
    FROM_RESTORE,
    // Opened from the long press context menu. Will be brought to the
    // foreground.
    // Like FROM_CHROME_UI, but also sets up a parent/child relationship like
    // FROM_LINK.
    FROM_LONGPRESS_FOREGROUND,
    // Opened from the long press context menu. Will not be brought to the
    // foreground.
    // Like FROM_CHROME_UI, but also sets up a parent/child relationship like
    // FROM_LINK.
    FROM_LONGPRESS_BACKGROUND,
    // Changed windows by moving from one activity to another. Will be opened
    // in the foreground.
    FROM_REPARENTING,
    // Opened from a launcher shortcut.
    FROM_LAUNCHER_SHORTCUT,
    // The tab is created by CCT in the background and detached from
    // ChromeActivity.
    FROM_SPECULATIVE_BACKGROUND_CREATION,
    // Opened in the background from Browser Actions context menu.
    FROM_BROWSER_ACTIONS,
    // Opened by an external application launching a new Chrome incognito tab.
    FROM_LAUNCH_NEW_INCOGNITO_TAB,
    // Opened a non-restored tab during the startup process
    FROM_STARTUP,
    // Opened from the start surface.
    // This is deprecated.
    FROM_START_SURFACE,
    // Opened from Tab group UI.
    // Tab group UI include:
    // - "+" button in the bottom tab strip
    // - "+" button in the tab grid dialog
    // - "New tab in group" option in the tab strip group context menu
    // - "Reopen" action in shared tab group messages.
    FROM_TAB_GROUP_UI,
    // Open from the long press context menu item 'Open in new tab in group'.
    // Will not be brought to the foreground.
    FROM_LONGPRESS_BACKGROUND_IN_GROUP,
    // Opened from an app widget.
    FROM_APP_WIDGET,
    // Open from the long press context menu item 'Open in Incognito Tab'.
    // This is deprecated; use `FROM_LONGPRESS_FOREGROUND` in new code.
    FROM_LONGPRESS_INCOGNITO,
    // Opened in background from Recent Tabs. This is a non-link launch with no
    // parent/child relationship. The tab is added to the end of the TabModel.
    // This does not include opening in the current tab.
    FROM_RECENT_TABS,
    // Opened from a Reading list. When going "back" on Android, the Reading
    // list should be reopened.
    FROM_READING_LIST,
    // Opened from Tab Switcher UI.
    FROM_TAB_SWITCHER_UI,
    // Opened from the Restore Tabs UI. When restoring synced tabs the first
    // tab is opened but not brought to the foreground.
    FROM_RESTORE_TABS_UI,
    // Opened to load an omnibox search query in a new tab.
    FROM_OMNIBOX,
    // Used for tab pre-warming where the reason for tab creation is not yet
    // known.
    UNSET,
    // Used when opening a tab in the background at an explicit index (e.g., to
    // keep synced tab groups up to date, or for tabs received via Send Tab to
    // Self). This does not trigger adjacency logic in Java, allowing the
    // requested position to be respected.
    FROM_SYNC_BACKGROUND,
    // Open most recent tab in foregroud, used by ctrl-shift-t to restore
    // most recently closed tab or tabs.
    FROM_RECENT_TABS_FOREGROUND,
    // Open a new tab to prevent collaborations from having 0 tabs.
    FROM_COLLABORATION_BACKGROUND_IN_GROUP,
    // Opened from the bookmark bar. Will not be brought to the foreground.
    FROM_BOOKMARK_BAR_BACKGROUND,
    // Changed windows by moving from one activity to another. Will be opened
    // in the background. Use FROM_REPARENTING above to open the re-parented tab
    // in the foreground.
    FROM_REPARENTING_BACKGROUND,
    // From history navigation (back / forward) when opening a new tab/window in
    // the background.
    FROM_HISTORY_NAVIGATION_BACKGROUND,
    // From history navigation (back / forward) when opening a new tab/window in
    // the foreground.
    FROM_HISTORY_NAVIGATION_FOREGROUND,
    // Like FROM_LONGPRESS_FOREGROUND, but used when the parent tab is part of a
    // group.
    FROM_LONGPRESS_FOREGROUND_IN_GROUP,
    // Open tab using the TabListInterface API. This tab is created
    // programmatically from operations such as OpenTab or DuplicateTab.
    FROM_TAB_LIST_INTERFACE,
    // Open a link, creating a new window.
    FROM_LINK_CREATING_NEW_WINDOW,
    // Like FROM_CHROME_UI, and opens a tip notification, creating a new tab.
    FROM_TIPS_NOTIFICATIONS,
    // Open tab using the TabListInterface API in the background.
    FROM_TAB_LIST_INTERFACE_BACKGROUND,
    // Opened to load the first URL specified in the session startup URLs user
    // preference.
    FROM_SESSION_STARTUP_WITH_URLS_PREF,
    // Opened to load an omnibox search query in a new tab in the background.
    FROM_OMNIBOX_BACKGROUND,
    // Restored by undoing a tab closure: created in the background at the
    // requested index; selection is handled by the restore logic.
    FROM_UNDO_CLOSURE,
    // Opened via automatic/programmatic top-level navigation (e.g.,
    // `PAGE_TRANSITION_AUTO_TOPLEVEL` in `browser_navigator_android.cc`).
    FROM_AUTO_TOPLEVEL,
    // Must be last.
    SIZE
  };
  // When adding a new TabLaunchType, make sure to update the following files.
  // Some of the files have multiple switch cases for TabLaunchType, so make
  // sure to update all of them! Note that there are likely other files that
  // need to be updated depending on the desired side-effects of the new
  // TabLaunchType.
  //
  // Long term, this would ideally be refactored to a traits system such that
  // the different types of side-effects are canonically defined, and listed
  // explicitly for each TabLaunchType in a single location.
  //
  // Multiple lines are not supported by IFTTT.
  // clang-format off
  // LINT.ThenChange(//tools/metrics/histograms/metadata/new_tab_page/enums.xml:TabLaunchType,//chrome/browser/tab/java/src/org/chromium/chrome/browser/tab/TabLaunchTypeUtils.java,//chrome/browser/tabpersistence/android/java/src/org/chromium/chrome/browser/tabpersistence/flatbuffer/tab_state_common.fbs,//chrome/browser/tabpersistence/android/java/src/org/chromium/chrome/browser/tabpersistence/FlatBufferTabStateSerializer.java)
  // clang-format on

  // Various ways tabs can be closed.
  // Values must be numbered from 0 and can't have gaps.
  // GENERATED_JAVA_ENUM_PACKAGE: org.chromium.chrome.browser.tabmodel
  enum class TabClosingSource {
    // Tab closing from all other sources.
    UNKNOWN,
    // Tab closing is from tablet tab strip.
    TABLET_TAB_STRIP,
    // Tab closing is from keyboard shortcut.
    KEYBOARD_SHORTCUT,
    // Tab closing is from vertical tab strip.
    VERTICAL_TAB_STRIP,
    // Tab closing is from Quick Delete.
    QUICK_DELETE,
    // Tab closing is from grid tab switcher.
    GRID_TAB_SWITCHER,
    // Tab closing is from bottom tab group strip.
    BOTTOM_TAB_GROUP_STRIP,
    // Tab closing is from Clear Browsing Data.
    CLEAR_BROWSING_DATA,
    // Must be last.
    SIZE
  };

  // Various ways tabs can be selected.
  // Values must be numbered from 0 and can't have gaps.
  // GENERATED_JAVA_ENUM_PACKAGE: org.chromium.chrome.browser.tab
  enum class TabSelectionType {
    // Selection of adjacent tab when the active tab is closed in foreground.
    FROM_CLOSE,
    // Selection of adjacent tab when the active tab is closed upon app exit.
    FROM_EXIT,
    // Selection of newly created tab (e.g. for a URL intent or NTP).
    FROM_NEW,
    // User-originated switch to existing tab or selection of main tab on app
    // startup.
    FROM_USER,
    // User-originated switch to existing tab from Omnibox tab switch
    // suggestions.
    FROM_OMNIBOX,
    // Selection of a previously closed tab when closure is undone.
    FROM_UNDO,
    // Selection of a tab when an item is dragged in the UI, requiring an active
    // tab representation.
    FROM_DRAG,
    // Must be last.
    SIZE
  };

  // Various types of user agent.
  // Values must be numbered from 0 and can't have gaps.
  // GENERATED_JAVA_ENUM_PACKAGE: org.chromium.chrome.browser.tab
  enum class TabUserAgent {
    // Choose user agent based on default setting.
    DEFAULT,
    // Use mobile user agent.
    MOBILE,
    // Use desktop user agent.
    DESKTOP,
    // User agent not set, due to an earlier version not having the user agent
    // bit.
    UNSET,
    // Must be last.
    SIZE
  };

  TabModel(const TabModel&) = delete;
  TabModel& operator=(const TabModel&) = delete;

  virtual Profile* GetProfile();
  virtual const Profile* GetProfile() const;
  virtual bool IsOffTheRecord() const;
  virtual sync_sessions::SyncedWindowDelegate* GetSyncedWindowDelegate() const;
  virtual SessionID GetSessionId() const;
  virtual sessions::LiveTabContext* GetLiveTabContext() const;

  virtual content::WebContents* GetActiveWebContents() const;
  virtual content::WebContents* GetWebContentsAt(int index) const = 0;
  // This will return NULL if the tab has not yet been initialized.
  virtual TabAndroid* GetTabAt(int index) const = 0;
  virtual bool HasTab(TabAndroid* tab) const = 0;
  virtual std::vector<tabs::TabHandle> GetOrderedMultiSelectedTabs() const = 0;
  virtual jni_zero::ScopedJavaLocalRef<JTabModel> GetJavaObject() const = 0;

  virtual void SetActiveIndex(int index) = 0;
  virtual void ForceCloseAllTabs() = 0;
  virtual void CloseTabAt(int index) = 0;
  std::unique_ptr<content::WebContents> DetachWebContents(
      tabs::TabHandle tab) override = 0;

  // Creates a tab at `index` owning `web_contents`. Returns nullptr for
  // non-standard models (`GetTabModelType() != TabModelType::kStandard`) or on
  // failure, and may return a tab with no `WebContents`.
  virtual tabs::TabInterface* CreateTab(
      TabAndroid* parent,
      std::unique_ptr<content::WebContents> web_contents,
      int index,
      TabLaunchType type,
      bool should_pin) = 0;

  // Creates a frozen tab at `index` from a serialized `WebContentsState` direct
  // `ByteBuffer` (`web_contents_state_buffer`, version
  // `web_contents_state_version`) without instantiating a
  // `content::WebContents`. Only supported on archived
  // (`TabModelType::kArchived`) non-off-the-record models; returns nullptr
  // otherwise, if `web_contents_state_buffer` is null, or if creation fails.
  virtual tabs::TabInterface* CreateFrozenTab(
      int index,
      jni_zero::JavaRef<JByteBuffer> web_contents_state_buffer,
      int web_contents_state_version,
      TabLaunchType type,
      bool should_pin) = 0;

  using TabListInterface::OpenTab;
  // Opens a new tab at `index` with `launch_type`. Activates the newly created
  // tab unless `launch_type` is
  // `TabLaunchType::FROM_TAB_LIST_INTERFACE_BACKGROUND`.
  virtual tabs::TabInterface* OpenTab(const GURL& url,
                                      int index,
                                      TabLaunchType launch_type) = 0;

  virtual void HandlePopupNavigation(TabAndroid* parent,
                                     NavigateParams* params) = 0;

  // Used by Developer Tools to create a new tab with a given URL.
  // Replaces CreateTabForTesting.
  virtual content::WebContents* CreateNewTabForDevTools(const GURL& url,
                                                        bool new_window) = 0;

  // Return true if we are currently restoring sessions asynchronously.
  virtual bool IsSessionRestoreInProgress() const = 0;

  // Return true if this class is the currently selected in the correspond
  // tab model selector.
  virtual bool IsActiveModel() const = 0;

  // Adds an observer to this TabModel.
  virtual void AddObserver(TabModelObserver* observer) = 0;

  // Removes an observer from this TabModel.
  virtual void RemoveObserver(TabModelObserver* observer) = 0;

  // Return the count of non-custom tabs that were created or had a navigation
  // committed within the time range [`begin_time`, `end_time`).
  virtual int GetTabCountNavigatedInTimeWindow(
      const base::Time& begin_time,
      const base::Time& end_time) const = 0;

  // Closes non-custom tabs that were created or had a navigation
  // committed within the time range [`begin_time`, `end_time`).
  virtual void CloseTabsNavigatedInTimeWindow(const base::Time& begin_time,
                                              const base::Time& end_time) = 0;

  virtual tabs::TabStripCollection* GetTabStripCollection(
      base::PassKey<tabs_api::AndroidTabStripModelAdapter>) = 0;

  chrome::android::ActivityType activity_type() const { return activity_type_; }
  std::optional<chrome::android::CustomTabProfileType> custom_tab_profile_type()
      const {
    if (has_custom_tab_profile_type_) {
      return custom_tab_profile_type_value_;
    }
    return std::nullopt;
  }
  TabModelType GetTabModelType() const { return tab_model_type_; }
  bool IsEmptyRegularModelForEphemeralOrIncognitoCct() const;

 protected:
  TabModel(Profile* profile,
           chrome::android::ActivityType activity_type,
           std::optional<chrome::android::CustomTabProfileType>
               custom_tab_profile_type,
           TabModelType tab_model_type);
  ~TabModel() override;

  // Instructs the TabModel to broadcast a notification that all tabs are now
  // loaded from storage.
  void BroadcastSessionRestoreComplete();

  // Sets the `SessionID`.
  //
  // `BrowserWindowInterface` is the source of truth for `SessionID`. This
  // method will be called when the `TabModel` becomes associated or dissociated
  // with a `BrowserWindowInterface`.
  void SetSessionId(SessionID sessionId);

 private:
  // The LiveTabContext associated with TabModel.
  // Used to restore closed tabs through the TabRestoreService.
  std::unique_ptr<AndroidLiveTabContext> live_tab_context_;

  // The SyncedWindowDelegate associated with this TabModel.
  std::unique_ptr<SyncedWindowDelegateAndroid> synced_window_delegate_;

  raw_ptr<Profile, DanglingUntriaged> profile_;

  // Unique identifier of this TabModel for session restore. This id is only
  // unique within the current session, and is not guaranteed to be unique
  // across sessions.
  SessionID session_id_;

  chrome::android::ActivityType activity_type_;
  TabModelType tab_model_type_;
  chrome::android::CustomTabProfileType custom_tab_profile_type_value_ =
      chrome::android::CustomTabProfileType::kRegular;
  bool has_custom_tab_profile_type_ = false;

  // Records metrics about which percentage of syncable tabs are actually
  // synced.
  void RecordActualSyncedTabsHistogram();
};

#endif  // CHROME_BROWSER_UI_ANDROID_TAB_MODEL_TAB_MODEL_H_
