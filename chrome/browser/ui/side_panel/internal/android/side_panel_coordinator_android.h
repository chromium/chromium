// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_SIDE_PANEL_INTERNAL_ANDROID_SIDE_PANEL_COORDINATOR_ANDROID_H_
#define CHROME_BROWSER_UI_SIDE_PANEL_INTERNAL_ANDROID_SIDE_PANEL_COORDINATOR_ANDROID_H_

#include <jni.h>

#include "base/check.h"
#include "base/memory/raw_ptr.h"
#include "chrome/browser/ui/android/tab_model/tab_model.h"
#include "chrome/browser/ui/side_panel/internal/android/jni_headers/SidePanelCoordinatorAndroidBridge_shared_jni.h"
#include "chrome/browser/ui/side_panel/internal/android/side_panel_deferred_entry_tracker.h"
#include "chrome/browser/ui/side_panel/internal/android/side_panel_tab_model_observer.h"
#include "chrome/browser/ui/side_panel/side_panel_enums.h"
#include "chrome/browser/ui/side_panel/side_panel_ui_base.h"
#include "third_party/jni_zero/jni_zero.h"
#include "ui/base/unowned_user_data/scoped_unowned_user_data.h"

class BrowserWindowInterface;
class SidePanelEntryWaiter;
class TabAndroid;

// Android implementation of `SidePanelUIBase`.
//
// It's named as `SidePanelCoordinatorAndroid` to be consistent with
// `SidePanelCoordinator`, which is the main `SidePanelUIBase` implementation on
// Windows, Mac, and Linux.
//
// The word "coordinator" does not refer to the "coordinator" component in
// Chrome Android MVC UI Architecture:
// https://chromium.googlesource.com/chromium/src/+/HEAD/docs/ui/android/mvc_overview.md
class SidePanelCoordinatorAndroid : public SidePanelUIBase {
 public:
  // Returns the `SidePanelCoordinatorAndroid` associated with the given
  // `browser`. A `nullptr` will be returned if `browser` is a `nullptr`.
  // Note: Production callers should prefer `SidePanelUI::From(browser)`.
  static SidePanelCoordinatorAndroid* From(BrowserWindowInterface* browser);

  SidePanelCoordinatorAndroid(
      JNIEnv* env,
      jni_zero::JavaRef<JSidePanelCoordinatorAndroidBridge> java_coordinator,
      BrowserWindowInterface* browser);

  ~SidePanelCoordinatorAndroid() override;

  SidePanelCoordinatorAndroid(const SidePanelCoordinatorAndroid&) = delete;
  SidePanelCoordinatorAndroid& operator=(const SidePanelCoordinatorAndroid&) =
      delete;

  // Implements Java `SidePanelCoordinatorAndroidBridge.Natives`. These methods
  // are called from Java via JNI, see `SidePanelCoordinatorAndroidBridge.java`.
  void Init();
  void Destroy();
  void ClosePanel(bool suppress_animations);
  bool HasContentToShow(TabAndroid* tab);
  void OnPanelContainerUpdated(int old_width, int new_width);
  void OnPanelContentReplaced();
  void OnPanelResized(int width_dp);
  void OnActiveChanged(bool active);
  void OnWillAutoClose(bool is_showable);
  void OnWillAutoRestore();

  // Implements `SidePanelUI`:
  void ShowFrom(SidePanelEntryKey entry_key,
                gfx::Rect starting_bounds_in_browser_coordinates) override;
  void Close(SidePanelEntryHideReason hide_reason,
             bool suppress_animations) override;
  void Toggle(SidePanelEntryKey key,
              SidePanelOpenTrigger open_trigger) override;
  void OverrideContentsWidth(int width) override;
  void ResetContentsWidthOverride() override;
  bool CanShow() const override;
  void OnActiveTabChanged(content::WebContents* old_contents,
                          content::WebContents* new_contents,
                          bool tab_removed_for_deletion) override;
  content::WebContents* GetWebContentsForTest(SidePanelEntryId id) override;
  void DisableAnimationsForTesting() override;
  void SetNoDelaysForTesting(bool no_delays_for_testing) override;

  /////////////////////////////////////////////////////////////////
  //   Start of public functions for SidePanelTabModelObserver   //
  /////////////////////////////////////////////////////////////////

  // Called when all tabs will be closed. The closure can be undone.
  void OnAllTabsWillClose();

  // Called right before all tabs are destroyed. This can't be undone.
  void OnAllTabsWillBeDestroyed();

  // Called when a tab is closed, but the closure can be undone.
  void OnTabClosed(TabAndroid* tab);

  // Called when the given `tab` is removed from this window's TabModel and
  // _has_ become the active tab of another window.
  void OnTabReparented(TabAndroid* tab);

  // Called when the active tab changes.
  void OnTabSelected(TabAndroid* new_tab);

  // Called right before a tab is destroyed. This can't be undone.
  void OnTabWillBeDestroyed(TabAndroid* tab);

  /////////////////////////////////////////////////////////////////
  //    End of public functions for SidePanelTabModelObserver    //
  /////////////////////////////////////////////////////////////////

  /////////////////////////////////////////////////////////////////
  //            Start of functions for testing                   //
  /////////////////////////////////////////////////////////////////

  // See the Java
  // `SidePanelContainerCoordinatorImpl#pauseContentReplacementForTesting`
  // for documentation.
  void PauseContentReplacementForTesting();

  // See the Java
  // `SidePanelContainerCoordinatorImpl#resumeContentReplacementForTesting`
  // for documentation.
  void ResumeContentReplacementForTesting();

  // See the Java
  // `SidePanelContainerCoordinator#simulateAutoCloseConditionForTesting`
  // for documentation.
  void SimulateAutoCloseConditionForTesting();

  // See the Java
  // `SidePanelContainerCoordinator#simulateAutoRestoreConditionForTesting`
  // for documentation.
  void SimulateAutoRestoreConditionForTesting();

  // See the Java
  // `SidePanelContainerCoordinatorImpl#simulateTopControlsHeightChangeForTesting`
  // for documentation.
  void SimulateTopControlsHeightChangeForTesting();

  SidePanelState GetStateForTesting();
  int GetContainerWidthForTesting();
  SidePanelEntryWaiter* GetWaiterForTesting() { return waiter(); }
  const SidePanelDeferredEntryTracker& GetDeferredEntryTrackerForTesting()
      const {
    return deferred_entry_tracker_;
  }
  bool HasPendingReplacedEntryForTesting() const;

  /////////////////////////////////////////////////////////////////
  //            End of functions for testing                     //
  /////////////////////////////////////////////////////////////////

 protected:
  // Implements `SidePanelUIBase`:
  void Show(UniqueKey key,
            std::optional<SidePanelOpenTrigger> open_trigger,
            const DisplayOptions& options) override;
  void PopulateSidePanel(
      const DisplayOptions& options,
      const UniqueKey& unique_key,
      std::optional<SidePanelOpenTrigger> open_trigger,
      SidePanelEntry* entry,
      std::optional<SidePanelNativeView> content_view) override;
  void MaybeShowEntryOnTabStripModelChanged(
      SidePanelRegistry* old_contextual_registry,
      SidePanelRegistry* new_contextual_registry) override;

 private:
  // Delegates to `SidePanelRegistry::ClearCachedEntryViews` in all
  // `SidePanelRegistry` instances accessible from this class, including
  // the window-scoped registry and all contextual (tab-scoped) registries.
  void ClearCachedEntryViews(bool include_active_entry = false);

  UniqueKey GetCurrentKeyNonNull() const;
  SidePanelEntry* GetEntryForCurrentKeyNonNull() const;

  // Returns the side panel container width (in dp) persisted for `entry`, i.e.
  // the width the user last picked for it by resizing the side panel, or
  // nullopt if there's none.
  std::optional<int32_t> GetPersistedPanelWidthDp(
      const SidePanelEntry& entry) const;

  // The key for a `SidePanelEntry` that can be shown.
  struct ShowableKey {
    UniqueKey key;

    // Set if `key` comes from `deferred_entry_tracker_`.
    std::optional<SidePanelDeferredEntryTracker::DeferredReason>
        deferred_reason;
  };
  std::optional<ShowableKey> GetKeyToShow(TabAndroid* tab) const;

  jni_zero::ScopedJavaLocalRef<JSidePanelCoordinatorAndroidBridge>
  java_coordinator() const;

  // Starts opening the side panel.
  // This should only be called when the side panel isn't currently shown.
  // `FinishOpeningPanel()` will be called when the side panel is fully opened.
  void StartOpeningPanel(
      SidePanelEntry* entry,
      const UniqueKey& unique_key,
      bool suppress_animations,
      std::unique_ptr<SidePanelNativeViewAndroid> native_view);

  // Completes the state updates for opening the side panel.
  void FinishOpeningPanel();

  // Starts closing the side panel.
  // This should only be called when the side panel is currently shown.
  // `FinishClosingPanel()` will be called when the side panel is fully closed.
  void StartClosingPanel(SidePanelEntryHideReason hide_reason,
                         bool suppress_animations);

  // Completes the state updates for closing the side panel.
  void FinishClosingPanel();

  // Starts replacing the entry shown in the side panel.
  // This should only be called when the side panel is already shown.
  // `OnPanelContentReplaced()` will be called when the side panel content is
  // fully replaced.
  void StartReplacingPanelContent(
      SidePanelEntry* new_entry,
      const UniqueKey& new_key,
      SidePanelOpenTrigger open_trigger,
      std::unique_ptr<SidePanelNativeViewAndroid> native_view);

  // Immediately completes any pending UI changes on the Java side, including
  // ongoing open/close animations and pending content replacement.
  //
  // This will also complete all state updates scheduled at the end of those UI
  // changes and ensure the side panel is in a stable state.
  void CompletePendingUiChanges();

  // Immediately completes any pending content replacement on the Java side.
  void CompletePendingContentReplacement();

  // Calls `CompletePendingUiChanges()` if pending UI changes involve an entry
  // that belongs to `tab`, i.e. if:
  // - The current entry belongs to `tab` and the side panel is opening/closing
  //   with an animation, or
  // - The pending replaced entry belongs to `tab`.
  void CompletePendingUiChangesForTab(TabAndroid* tab);

  // The current state of the Side Panel.
  //
  // `kOpening`: set as soon as the side panel starts opening.
  // `kShown`: set after the side panel is fully opened.
  // `kClosing`: set as soon as the side panel starts closing.
  // `kClosed`: set after the side panel is fully closed.
  //
  // State changes always start from a _stable_ state (`kOpening` or `kShown`).
  // If a `Show()`/`Close()` request is received when the state is `kOpening` or
  // `kClosing`, we'll always reach a stable state first, then make state
  // changes for the new request.
  //
  // For example, if a `Close()` request is received when the state is
  // `kOpening`, we'll fast-forward the opening animation to its end so the
  // state becomes `kShown`, then change it to `kClosing`.
  //
  // In other words:
  // - `kOpening` will always be followed by `kShown`.
  // - `kClosing` will always be followed by `kClosed`.
  // - We don't allow state transitions from `kOpening` to `kClosing` or vice
  //   versa.
  //
  // This makes the state transitions easier to reason about and less
  // error-prone.
  SidePanelState state_ = SidePanelState::kClosed;

  // Tracks the `SidePanelEntryHideReason` for the current (pending) "close side
  // panel" operation since animations make the operation async.
  std::optional<SidePanelEntryHideReason> pending_panel_close_reason_;

  // Tracks the entry that is being replaced since the "replace side panel
  // content" operation can be async.
  // See the Java
  // `SidePanelContainerCoordinatorImpl#startReplacingPanelContent` for
  // details.
  struct PendingReplacedEntry {
    UniqueKey key;
    raw_ptr<SidePanelEntry> entry;
    SidePanelEntryHideReason hide_reason;
  };
  std::optional<PendingReplacedEntry> pending_replaced_entry_;

  // A weak reference to the Java `SidePanelCoordinatorAndroid`, which is
  // the sole owner of the C++ `SidePanelCoordinatorAndroid`.
  jni_zero::ScopedJavaGlobalWeakRef<JSidePanelCoordinatorAndroidBridge>
      java_coordinator_;

  SidePanelDeferredEntryTracker deferred_entry_tracker_{browser()};

  SidePanelTabModelObserver tab_model_observer_;
};

#endif  // CHROME_BROWSER_UI_SIDE_PANEL_INTERNAL_ANDROID_SIDE_PANEL_COORDINATOR_ANDROID_H_
