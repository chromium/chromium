// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/side_panel/internal/android/side_panel_coordinator_android.h"

#include <jni.h>

#include <optional>

#include "base/android/jni_string.h"
#include "base/check.h"
#include "base/containers/flat_map.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/logging.h"
#include "base/metrics/histogram_functions.h"
#include "base/no_destructor.h"
#include "base/notreached.h"
#include "base/strings/strcat.h"
#include "base/values.h"
#include "chrome/browser/android/tab_android.h"
#include "chrome/browser/flags/android/chrome_feature_list.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/tab_list/tab_list_interface.h"
#include "chrome/browser/ui/android/tab_model/tab_model.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/side_panel/android/side_panel_native_view_android.h"
#include "chrome/browser/ui/side_panel/internal/android/side_panel_tab_model_observer.h"
#include "chrome/browser/ui/side_panel/side_panel_entry.h"
#include "chrome/browser/ui/side_panel/side_panel_entry_id.h"
#include "chrome/browser/ui/side_panel/side_panel_entry_waiter.h"
#include "chrome/browser/ui/side_panel/side_panel_enums.h"
#include "chrome/browser/ui/side_panel/side_panel_enums_utils.h"
#include "chrome/browser/ui/side_panel/side_panel_metrics.h"
#include "chrome/browser/ui/side_panel/side_panel_util.h"
#include "chrome/common/pref_names.h"
#include "components/prefs/pref_service.h"
#include "components/prefs/scoped_user_pref_update.h"
#include "components/tabs/public/tab_interface.h"
#include "third_party/jni_zero/default_conversions.h"
#include "third_party/jni_zero/jni_zero.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "ui/base/base_window.h"
#include "ui/base/models/image_model.h"
#include "ui/display/display.h"
#include "ui/display/screen.h"
#include "ui/gfx/android/java_bitmap.h"
#include "ui/gfx/image/image_skia.h"
#include "ui/gfx/image/image_skia_rep.h"
#include "ui/gfx/native_ui_types.h"

// Must come after headers that provide symbols used by @JniType.
#include "chrome/browser/ui/side_panel/internal/android/jni_headers/SidePanelCoordinatorAndroidBridge_jni.h"
#include "chrome/browser/ui/side_panel/internal/android/jni_headers/SidePanelResizeManager_jni.h"

#define LOG_TAG "SidePanelCoordinatorAndroid"
#define SPLOG(message)                                     \
  if (base::FeatureList::IsEnabled(                        \
          chrome::android::kEnableAndroidSidePanelLogs)) { \
    LOG(ERROR) << LOG_TAG << ": " << message;              \
  }

namespace {
using DeferredEntry = SidePanelDeferredEntryTracker::DeferredEntry;
using DeferredReason = SidePanelDeferredEntryTracker::DeferredReason;

constexpr char kAndroidSidePanelHistogramPrefix[] = "SidePanel.Android";

void RecordAutoCloseOrRestoreOnSpaceChange(SidePanelEntry* entry,
                                           bool is_auto_close) {
  if (!entry) {
    return;
  }
  std::string_view entry_name =
      SidePanelEntryIdToHistogramName(entry->key().id());
  std::string_view action =
      is_auto_close ? ".OnWillAutoClose" : ".OnWillAutoRestore";
  base::UmaHistogramBoolean(
      base::StrCat({kAndroidSidePanelHistogramPrefix, ".", entry_name, action}),
      true);
}
// `SidePanelUIBase` already registers `SidePanelUI` with `UnownedUserDataHost`,
// so `SidePanelCoordinatorAndroid` cannot register a second `UnownedUserData`
// entry in the same inheritance hierarchy. Production code should use
// `SidePanelUI::From(browser)`; this map backs `From()` for Android-specific
// browser tests.
base::flat_map<const BrowserWindowInterface*,
               raw_ptr<SidePanelCoordinatorAndroid>>&
GetCoordinatorsMap() {
  static base::NoDestructor<base::flat_map<
      const BrowserWindowInterface*, raw_ptr<SidePanelCoordinatorAndroid>>>
      coordinators;
  return *coordinators;
}

// Returns the header icon for `entry` as a bitmap at `browser`'s display
// scale, or std::nullopt if there's no supported icon.
std::optional<SkBitmap> GetHeaderIconBitmap(SidePanelEntry* entry,
                                            BrowserWindowInterface* browser) {
  CHECK(browser);
  ui::BaseWindow* base_window = browser->GetWindow();
  CHECK(base_window);
  gfx::NativeWindow native_window = base_window->GetNativeWindow();
  CHECK(native_window);

  const ui::ImageModel* icon = entry->GetProperty(kSidePanelIconKey);
  if (!icon || !icon->IsImage()) {
    return std::nullopt;
  }

  float scale_factor = 1.0f;
  if (display::Screen* screen = display::Screen::Get()) {
    scale_factor =
        screen->GetDisplayNearestWindow(native_window).device_scale_factor();
  }
  gfx::ImageSkia image_skia = icon->GetImage().AsImageSkia();
  SkBitmap bitmap = image_skia.GetRepresentation(scale_factor).GetBitmap();
  if (bitmap.isNull()) {
    return std::nullopt;
  }
  return bitmap;
}
}  // namespace

using jni_zero::AttachCurrentThread;
using jni_zero::JavaRef;
using jni_zero::ScopedJavaLocalRef;

// static
SidePanelCoordinatorAndroid* SidePanelCoordinatorAndroid::From(
    BrowserWindowInterface* browser) {
  auto it = GetCoordinatorsMap().find(browser);
  return it != GetCoordinatorsMap().end() ? it->second : nullptr;
}

SidePanelCoordinatorAndroid::SidePanelCoordinatorAndroid(
    JNIEnv* env,
    JavaRef<jobject> java_coordinator,
    BrowserWindowInterface* browser)
    : SidePanelUIBase(browser),
      java_coordinator_(env, java_coordinator),
      tab_model_observer_(
          static_cast<TabModel*>(TabListInterface::From(browser)),
          this) {
  SPLOG("SidePanelCoordinatorAndroid Constructor - browser: " << browser);
  auto [it, inserted] = GetCoordinatorsMap().emplace(browser, this);
  CHECK(inserted);
}

SidePanelCoordinatorAndroid::~SidePanelCoordinatorAndroid() {
  SPLOG("SidePanelCoordinatorAndroid Destructor");
  size_t erased = GetCoordinatorsMap().erase(browser());
  CHECK_EQ(erased, 1u);
  ClearCachedEntryViews(/*include_active_entry=*/true);
  Java_SidePanelCoordinatorAndroidBridge_clearNativePtr(AttachCurrentThread(),
                                                        java_coordinator());
}

void SidePanelCoordinatorAndroid::Destroy() {
  SPLOG("Destroy - state: " << ToString(state_));

  // Settle any in-flight UI changes (open/close animations or content
  // replacement) while this object and the SidePanelEntries are still alive.
  //
  // Otherwise, the Java side would end the animations later, e.g. when
  // SideUiCoordinator is destroyed during Activity teardown, and the resulting
  // callbacks would find no native object to notify, leaving SidePanelEntries
  // without their final show/hide notifications.
  CompletePendingUiChanges();

  delete this;
}

void SidePanelCoordinatorAndroid::ClosePanel(bool suppress_animations) {
  SPLOG("ClosePanel");
  Close(SidePanelEntryHideReason::kSidePanelClosed, suppress_animations);
}

bool SidePanelCoordinatorAndroid::HasContentToShow(TabAndroid* tab) {
  return GetKeyToShow(tab).has_value();
}

void SidePanelCoordinatorAndroid::OnPanelContainerUpdated(int old_width,
                                                          int new_width) {
  SPLOG("OnPanelContainerUpdated - old_width: "
        << old_width << ", new_width: " << new_width
        << ", state: " << ToString(state_));

  if (old_width == new_width) {
    return;
  }

  // The side panel has finished opening.
  if (old_width == 0 && new_width > 0) {
    CHECK_EQ(state_, SidePanelState::kOpening);
    FinishOpeningPanel();
    return;
  }

  // The side panel has finished closing.
  if (old_width > 0 && new_width == 0) {
    CHECK_EQ(state_, SidePanelState::kClosing);
    FinishClosingPanel();
  }
}

void SidePanelCoordinatorAndroid::OnPanelContentReplaced() {
  SPLOG("OnPanelContentReplaced");

  CHECK(pending_replaced_entry_);

  raw_ptr<SidePanelEntry> entry = pending_replaced_entry_->entry;
  SidePanelEntryHideReason hide_reason = pending_replaced_entry_->hide_reason;
  pending_replaced_entry_ = std::nullopt;

  entry->OnEntryHidden(hide_reason);
}

void SidePanelCoordinatorAndroid::OnPanelResized(int width_dp) {
  SPLOG("OnPanelResized - width_dp: " << width_dp);

  // Persisted widths only apply while manual resizing is enabled.
  if (!Java_SidePanelResizeManager_isManualResizeEnabled(
          AttachCurrentThread())) {
    return;
  }

  std::optional<UniqueKey> key = current_key();
  CHECK(key);

  PrefService* pref_service = browser()->GetProfile()->GetPrefs();
  ScopedDictPrefUpdate update(pref_service, prefs::kSidePanelIdToWidth);
  update->Set(SidePanelEntryIdToString(key->key.id()), width_dp);
}

void SidePanelCoordinatorAndroid::OnActiveChanged(bool active) {
  SPLOG("OnActiveChanged - active: " << active);
  if (!active) {
    deferred_entry_tracker_.AddActiveEntries(DeferredReason::kInactiveTabModel);
    Close(SidePanelEntryHideReason::kBackgrounded,
          /*suppress_animations=*/true);
    return;
  }

  if (tabs::TabInterface* active_tab =
          TabListInterface::From(browser())->GetActiveTab()) {
    std::optional<DeferredEntry> deferred_entry =
        deferred_entry_tracker_.GetTabOrWindowScopedEntry(
            active_tab->GetHandle());
    if (deferred_entry) {
      Show(deferred_entry->key, SidePanelOpenTrigger::kTabChanged,
           DisplayOptions{.suppress_animations = true});
    }
  }
}

void SidePanelCoordinatorAndroid::ShowFrom(
    SidePanelEntryKey entry_key,
    gfx::Rect starting_bounds_in_browser_coordinates) {
  // On WML, ShowFrom() is for content morph animations, such as when side panel
  // content originates from a tab's WebContents and smoothly transitions into
  // its final side panel position.
  //
  // As of Aug 31, 2026, the only use case on WML is the "Tab-to-Panel"
  // transition for contextual tasks (AI Mode) and it is disabled (verified on
  // Canary M154.0.8036.0).
  //
  // Android doesn't support this UX.
  NOTREACHED() << "Not supported by Android UI";
}

void SidePanelCoordinatorAndroid::Close(SidePanelEntryHideReason hide_reason,
                                        bool suppress_animations) {
  SPLOG("Close - hide_reason: "
        << ToString(hide_reason) << ", suppress_animations: "
        << suppress_animations << ", state: " << ToString(state_));

  // We are about to change `state_`, so stop any pending load and complete any
  // pending UI changes to reach a stable `state_` first. This includes
  // notifying SidePanelEntries of the stable state.
  waiter()->ResetLoadingEntryIfNecessary();
  CompletePendingUiChanges();

  // Now we are in a stable state:
  if (state_ == SidePanelState::kClosed) {
    return;
  }

  StartClosingPanel(hide_reason, suppress_animations);
}

void SidePanelCoordinatorAndroid::OnAllTabsWillClose() {
  SPLOG("OnAllTabsWillClose");

  // When the user closes all tabs, such as via the three-dot menu in the Grid
  // Tab Switcher (GTS), we need to
  //
  // (a) add all active SidePanelEntries to DeferredEntryTracker so the
  // panel can be restored if the closure is undone, and
  // (b) explicitly close the side panel.
  //
  // When not all tabs are closed, OnTabSelected() will be called for the new
  // active tab and update the side panel states, including closing the panel
  // if the new active tab doesn't need it.
  //
  // When the user closes all tabs, OnTabSelected() won't be called, but we also
  // need to close the panel if it's shown. Otherwise, when the user creates a
  // new tab, the panel for a destroyed tab will remain.
  //
  // A common question might be: When the user creates a new tab after closing
  // all tabs, shouldn't OnTabSelected() fix the side panel states?
  //
  // The answer: Chrome on Android has a stable 0-tab UI state, such as when the
  // user has closed all tabs in GTS, but hasn't created any new tab. Side panel
  // should reflect this state because GTS is an overlay of the main browser UI.
  //
  // TODO(crbug.com/561677370): Create a new SidePanelEntryHideReason for more
  // clarity. `kBackgrounded` can make side panel features work, but it's for
  // when the user switches tabs.
  deferred_entry_tracker_.AddActiveEntries(
      DeferredReason::kPreparingForUndoTabClosure);
  Close(SidePanelEntryHideReason::kBackgrounded,
        /*suppress_animations=*/true);
}

void SidePanelCoordinatorAndroid::OnAllTabsWillBeDestroyed() {
  SPLOG("OnAllTabsWillBeDestroyed");

  deferred_entry_tracker_.ClearAllEntries();
}

void SidePanelCoordinatorAndroid::OnTabClosed(TabAndroid* tab) {
  SPLOG("OnTabClosed - tab: " << tab);
  CHECK(tab);

  // Complete pending UI changes involving `tab`'s entries now, while `tab` is
  // still alive. `tab` and its tab-scoped SidePanelRegistry (which owns its
  // entries) will be destroyed if the closure isn't undone.
  //
  // (1) If the current entry belongs to `tab` and the side panel is animating:
  // if the animation ends after `tab` is destroyed, the state updates at the
  // end of the animation (e.g. `FinishClosingPanel()`) won't be able to find
  // the current entry.
  //
  // (2) During a tab switch (tab_1 -> tab_2), if tab_2's side panel View
  // contains a ThinWebView, the Java side will delay removing tab_1's side
  // panel View until tab_2's ThinWebView has rendered the first frame. This is
  // to prevent UI flickers. This also means `OnPanelContentReplaced()` is
  // called when tab_1 has become inactive.
  //
  // If the tab switch is triggered by _closing_ tab_1, we must _not_ delay
  // removing tab_1's side panel View. Otherwise, when
  // `OnPanelContentReplaced()` is called, the `pending_replaced_entry_->entry`
  // will be an invalid pointer since tab_1 is already destroyed.
  CompletePendingUiChangesForTab(tab);
}

void SidePanelCoordinatorAndroid::OnTabReparented(TabAndroid* tab) {
  SPLOG("OnTabReparented - tab: " << tab);
  CHECK(tab);

  // `OnTabReparented()` is triggered when the `tab` is removed from this
  // SidePanelCoordinatorAndroid's window and has become the active tab in a
  // new window.
  //
  // If this coordinator (window) has a deferred entry for the `tab`, we should
  // set it as the tab's active entry so the side panel appears in the tab's new
  // host window.
  //
  // A scenario where this logic is necessary:
  // (1) Open a tab-scoped side panel.
  // (2) Make the window narrow enough so the side panel is auto-closed. The
  // tab's active entry will become a deferred entry.
  // (3) Move the tab to a new window that's wide enough for the side panel.
  // (4) The side panel should appear in the new window.
  if (std::optional<DeferredEntry> deferred_entry =
          deferred_entry_tracker_.GetTabScopedEntry(tab->GetHandle())) {
    if (SidePanelEntry* entry = GetEntryForUniqueKey(deferred_entry->key)) {
      if (auto* registry = SidePanelRegistry::From(tab)) {
        registry->SetActiveEntry(entry);
      }
    }
  }

  deferred_entry_tracker_.ClearTabScopedEntry(tab->GetHandle());

  // During a tab switch (tab_1 -> tab_2), if tab_2's side panel View
  // contains a ThinWebView, the Java side will delay removing tab_1's side
  // panel View until tab_2's ThinWebView has rendered the first frame. This is
  // to prevent UI flickers.
  //
  // The following logic targets the case where a tab switch is triggered by
  // _reparenting_ tab_1 to another window.
  //
  // In this case, we must _not_ delay removing tab_1's side panel View.
  // Otherwise, the destination window will activate tab_1 and show its
  // side panel, only for the async delay in the source window to finish
  // later and unexpectedly call OnEntryHidden(), permanently freezing tab_1's
  // UI in the destination window.
  //
  // For the same reason, also settle any in-flight animation of `tab`'s
  // entry before its cached Views are cleared below.
  CompletePendingUiChangesForTab(tab);

  if (auto* registry = SidePanelRegistry::From(tab)) {
    for (auto const& entry : registry->entries()) {
      entry->ClearCachedView();
    }
  }

  // In multi-tab windows, when the active tab is reparented out, the source
  // window activates another tab first. This triggers
  // `SidePanelTabModelObserver::DidSelectTab()`, which already
  // closes or replaces the side panel before this method runs, making any
  // additional cleanup here unnecessary.
  auto* tab_list = TabListInterface::From(browser());
  if (tab_list && tab_list->GetTabCount() > 0) {
    return;
  }

  // Specifically target the "Single-Tab Window Scenario" (e.g., tearing off
  // the sole tab in a window to create a new window or move it to another
  // window).
  //
  // In this case, because the source window is left with 0 tabs, Android's
  // `TabListInterface` cannot select a new active tab and never fires
  // `SidePanelTabModelObserver::DidSelectTab()`. Thus, the source
  // window's side panel remains open and `current_key()` still matches the
  // reparented tab here.
  //
  // Calling `Close()` here is critical: it synchronously detaches the
  // underlying cached Java view from the source window's view hierarchy. This
  // ensures that when the tab is inserted and activated in the destination
  // window, the Java view has no parent and can be attached safely without
  // throwing an `IllegalStateException: The specified child already has a
  // parent`.
  std::optional<UniqueKey> key = current_key();
  if (key && key->tab_handle && key->tab_handle.value() == tab->GetHandle()) {
    SPLOG("OnTabReparented - closing side panel for reparented tab.");
    Close(SidePanelEntryHideReason::kBackgrounded,
          /*suppress_animations=*/true);
  }
}

void SidePanelCoordinatorAndroid::OnTabSelected(TabAndroid* new_tab) {
  SPLOG("OnTabSelected - new_tab: " << new_tab);
  CHECK(new_tab);

  // Check if we have an entry to show for the new tab.
  if (std::optional<ShowableKey> showable_key = GetKeyToShow(new_tab)) {
    Show(showable_key->key, SidePanelOpenTrigger::kTabChanged,
         DisplayOptions{.suppress_animations = true});
    return;
  }

  // Otherwise, check if we need to close the side panel.
  if (state_ == SidePanelState::kOpening || state_ == SidePanelState::kShown) {
    Close(SidePanelEntryHideReason::kBackgrounded,
          /*suppress_animations=*/true);
  }
}

void SidePanelCoordinatorAndroid::OnTabWillBeDestroyed(TabAndroid* tab) {
  SPLOG("OnTabWillBeDestroyed - tab: " << tab);
  CHECK(tab);

  deferred_entry_tracker_.ClearTabScopedEntry(tab->GetHandle());
}

void SidePanelCoordinatorAndroid::OnWillAutoClose(bool is_showable) {
  SPLOG("OnWillAutoClose - is_showable: " << is_showable);

  // If side panel is auto-closed, but still showable, it means there is
  // sufficient space, so we use `kBackgrounded` as the "hide reason".
  //
  // Also, we don't need to add entries to `deferred_entry_tracker_` because
  // if side panel is still showable, the closure should be voluntary.
  //
  // Please see the documentation of Java `SideUiContainer#onWillAutoClose` for
  // why this case can happen.
  if (is_showable) {
    Close(SidePanelEntryHideReason::kBackgrounded,
          /*suppress_animations=*/true);
    return;
  }

  // If side panel is auto-closed and not showable, it means there is
  // insufficient space, so we use `kWindowResized` as the "hide reason".
  //
  // Also, we need to add entries to `deferred_entry_tracker_` because if side
  // panel is not showable, the closure should be involuntary. When the
  // conditions allow side panel to open again, we'll need
  // `deferred_entry_tracker_` to restore it.
  RecordAutoCloseOrRestoreOnSpaceChange(GetEntryForCurrentKeyNonNull(),
                                        /*is_auto_close=*/true);
  deferred_entry_tracker_.AddActiveEntries(DeferredReason::kInsufficientSpace);

  // TODO(crbug.com/527985639): Rename `kWindowResized` as `kInsufficientSpace`.
  Close(SidePanelEntryHideReason::kWindowResized,
        /*suppress_animations=*/true);
}

void SidePanelCoordinatorAndroid::OnWillAutoRestore() {
  SPLOG("OnWillAutoRestore");

  tabs::TabInterface* active_tab =
      TabListInterface::From(browser())->GetActiveTab();
  CHECK(active_tab) << "active_tab must exist during OnWillAutoRestore()";

  std::optional<ShowableKey> showable_key =
      GetKeyToShow(TabAndroid::FromTabInterface(active_tab));
  CHECK(showable_key) << "showable_key must exist during OnWillAutoRestore()";

  if (!showable_key->deferred_reason) {
    Show(showable_key->key, SidePanelOpenTrigger::kTabChanged,
         DisplayOptions{.suppress_animations = true});
    return;
  }

  switch (*showable_key->deferred_reason) {
    case DeferredReason::kInsufficientSpace:
      RecordAutoCloseOrRestoreOnSpaceChange(
          GetEntryForUniqueKey(showable_key->key),
          /*is_auto_close=*/false);
      // TODO(crbug.com/527985639): Rename `kWindowResized` as
      // `kInsufficientSpace`.
      Show(showable_key->key, SidePanelOpenTrigger::kWindowResized,
           DisplayOptions{.suppress_animations = true});
      break;
    case DeferredReason::kInactiveTabModel:
    case DeferredReason::kPreparingForUndoTabClosure:
      Show(showable_key->key, SidePanelOpenTrigger::kTabChanged,
           DisplayOptions{.suppress_animations = true});
      break;
  }
}

void SidePanelCoordinatorAndroid::Init() {
  SPLOG("Init");
  // During tab tear-off (multi-window), a new Activity is created and the
  // reparented tab is added to the tab model before this coordinator and
  // its observer are constructed. Consequently, the observer misses the
  // initial active tab change event. We explicitly trigger it here during
  // initialization to restore the side panel state for the active tab.
  if (tabs::TabInterface* active_tab =
          TabListInterface::From(browser())->GetActiveTab()) {
    OnTabSelected(TabAndroid::FromTabInterface(active_tab));
  }
}

void SidePanelCoordinatorAndroid::Toggle(SidePanelEntryKey key,
                                         SidePanelOpenTrigger open_trigger) {
  SPLOG("Toggle - key: " << key.ToString()
                         << ", open_trigger: " << ToString(open_trigger));

  SidePanelEntry* entry = GetActiveContextualEntryForKey(key);
  if (!entry) {
    entry = SidePanelRegistry::From(browser())->GetEntryForKey(key);
  }
  if (!entry) {
    return;
  }

  // Before retrieving the current key, complete any pending UI changes to reach
  // a stable state.
  CompletePendingUiChanges();

  std::optional<UniqueKey> current_key = this->current_key();
  if (current_key && current_key->key == key) {
    Close(SidePanelEntryHideReason::kSidePanelClosed,
          /*suppress_animations=*/false);
    return;
  }

  std::optional<UniqueKey> unique_key = GetUniqueKeyForKey(key);
  if (unique_key.has_value()) {
    Show(unique_key.value(), open_trigger, DisplayOptions{});
  }
}

void SidePanelCoordinatorAndroid::OverrideContentsWidth(int width) {
  // TODO(crbug.com/580036068): Implement.
}

void SidePanelCoordinatorAndroid::ResetContentsWidthOverride() {
  // TODO(crbug.com/580036068): Implement.
}

bool SidePanelCoordinatorAndroid::CanShow() const {
  return Java_SidePanelCoordinatorAndroidBridge_canShow(
      AttachCurrentThread(), java_coordinator(), browser()->GetProfile());
}

void SidePanelCoordinatorAndroid::OnActiveTabChanged(
    content::WebContents* old_contents,
    content::WebContents* new_contents,
    bool tab_removed_for_deletion) {
  NOTREACHED()
      << "On Android, active tab changes are handled via OnTabSelected().";
}

content::WebContents*
SidePanelCoordinatorAndroid::GetWebContentsForTest(  // IN-TEST
    SidePanelEntryId id) {
  // On Android, side panels are built using native Android Views instead of
  // WebContents.
  return nullptr;
}

void SidePanelCoordinatorAndroid::DisableAnimationsForTesting() {  // IN-TEST
  if (java_coordinator()) {
    Java_SidePanelCoordinatorAndroidBridge_disableAnimationsForTesting(  // IN-TEST
        AttachCurrentThread(), java_coordinator());
  }
}

void SidePanelCoordinatorAndroid::SetNoDelaysForTesting(  // IN-TEST
    bool no_delays_for_testing) {
  waiter()->SetNoDelaysForTesting(no_delays_for_testing);  // IN-TEST
}

SidePanelState SidePanelCoordinatorAndroid::GetStateForTesting() {  // IN-TEST
  return state_;
}

int SidePanelCoordinatorAndroid::GetContainerWidthForTesting() {  // IN-TEST
  return Java_SidePanelCoordinatorAndroidBridge_getContainerWidthForTesting(  // IN-TEST
      AttachCurrentThread(), java_coordinator(), browser()->GetProfile());
}

void SidePanelCoordinatorAndroid::
    PauseContentReplacementForTesting() {  // IN-TEST
  Java_SidePanelCoordinatorAndroidBridge_pauseContentReplacementForTesting(  // IN-TEST
      AttachCurrentThread(), java_coordinator(), browser()->GetProfile());
}

void SidePanelCoordinatorAndroid::
    ResumeContentReplacementForTesting() {  // IN-TEST
  Java_SidePanelCoordinatorAndroidBridge_resumeContentReplacementForTesting(  // IN-TEST
      AttachCurrentThread(), java_coordinator(), browser()->GetProfile());
}

void SidePanelCoordinatorAndroid::
    SimulateAutoCloseConditionForTesting() {  // IN-TEST
  Java_SidePanelCoordinatorAndroidBridge_simulateAutoCloseConditionForTesting(  // IN-TEST
      AttachCurrentThread(), java_coordinator(), browser()->GetProfile());
}

void SidePanelCoordinatorAndroid::
    SimulateAutoRestoreConditionForTesting() {  // IN-TEST
  Java_SidePanelCoordinatorAndroidBridge_simulateAutoRestoreConditionForTesting(  // IN-TEST
      AttachCurrentThread(), java_coordinator(), browser()->GetProfile());
}

void SidePanelCoordinatorAndroid::
    SimulateTopControlsHeightChangeForTesting() {  // IN-TEST
  Java_SidePanelCoordinatorAndroidBridge_simulateTopControlsHeightChangeForTesting(  // IN-TEST
      AttachCurrentThread(), java_coordinator(), browser()->GetProfile());
}

bool SidePanelCoordinatorAndroid::
    HasPendingReplacedEntryForTesting()  // IN-TEST
    const {
  return pending_replaced_entry_.has_value();
}

void SidePanelCoordinatorAndroid::Show(
    UniqueKey key,
    std::optional<SidePanelOpenTrigger> open_trigger,
    const DisplayOptions& options) {
  const bool suppress_animations = options.suppress_animations;
  // TODO(crbug.com/503719405): Remove CHECK once param is non-optional.
  CHECK(open_trigger.has_value());
  SPLOG("Show - key: " << key << ", open_trigger: "
                       << (open_trigger ? ToString(*open_trigger) : "nullopt")
                       << ", suppress_animations: " << suppress_animations
                       << ", state: " << ToString(state_));

  SidePanelEntry* entry = GetEntryForUniqueKey(key);
  if (!entry) {
    return;
  }

  // Defer the show request if there is insufficient space to show the side
  // panel.
  if (!CanShow()) {
    SPLOG("Show - insufficient space; defer showing the entry.");
    deferred_entry_tracker_.AddEntry(key, DeferredReason::kInsufficientSpace);
    entry->OnEntryShowDeferred();
    return;
  }
  deferred_entry_tracker_.ClearEntry(key);

  // Check #IsSidePanelShowing() specifically to stay aligned with other
  // platforms.
  if (!IsSidePanelShowing()) {
    SetOpenedTimestamp(base::TimeTicks::Now());
    SidePanelMetrics::RecordSidePanelOpen(open_trigger);
  }
  SidePanelMetrics::RecordSidePanelShowOrChangeEntryTrigger(open_trigger);

  if (IsSidePanelShowing() && GetCurrentKeyNonNull() == key) {
    SPLOG("Show - Requested to show an entry that's already shown.");

    // If the current entry is the same as the new entry we're trying to show,
    // we should cancel loading the new entry and keep the side panel visible.
    waiter()->ResetLoadingEntryIfNecessary();

    if (state_ != SidePanelState::kClosing) {
      return;
    }

    // When we show an entry that's closing, we'll end the closing animation
    // first, then start showing the entry.
    //
    // Also, we should invoke the entry's OnEntryHideCancelled() and skip
    // OnEntryHidden().
    //
    // Therefore, we clear pending_panel_close_reason_ here so that when the
    // closing animation ends, OnPanelClosed() won't invoke OnEntryHidden().
    SPLOG("Show - Requested to show an entry that's closing");
    pending_panel_close_reason_ = std::nullopt;
    entry->OnEntryHideCancelled();
  }

  SidePanelMetrics::RecordEntryShowTriggeredMetrics(entry->key().id(),
                                                    open_trigger);

  waiter()->WaitForEntry(
      entry,
      base::BindOnce(&SidePanelCoordinatorAndroid::PopulateSidePanel,
                     base::Unretained(this), options, key, open_trigger));
}

void SidePanelCoordinatorAndroid::PopulateSidePanel(
    const DisplayOptions& options,
    const UniqueKey& unique_key,
    std::optional<SidePanelOpenTrigger> open_trigger,
    SidePanelEntry* entry,
    std::optional<SidePanelNativeView> content_view) {
  // TODO(crbug.com/594733383): Honor `options.focus_on_show` once a caller
  // requiring non-focusing side panel opens is enabled on Android.
  const bool suppress_animations = options.suppress_animations;
  // TODO(crbug.com/503719405): Remove CHECK once param is non-optional.
  CHECK(open_trigger.has_value());

  entry->set_last_open_trigger(open_trigger);
  SPLOG("PopulateSidePanel - unique_key: "
        << unique_key << ", suppress_animations: " << suppress_animations);
  std::unique_ptr<SidePanelNativeViewAndroid> native_view =
      content_view ? std::move(*content_view) : entry->GetContent();

  if (!native_view) {
    SPLOG("PopulateSidePanel - No native view found, returning.");
    return;
  }

  // We are about to change `state_`, so complete any pending UI changes to
  // reach a stable `state_` first. This includes notifying SidePanelEntries of
  // the stable state.
  CompletePendingUiChanges();

  if (!IsSidePanelShowing()) {
    StartOpeningPanel(entry, unique_key, suppress_animations,
                      std::move(native_view));
  } else {
    // Note: when we replace the side panel's UI contents, no animation should
    // be played. However, we can't CHECK(suppress_animations) as the side panel
    // feature calling Show() may not be aware of the current side panel state.
    StartReplacingPanelContent(entry, unique_key, *open_trigger,
                               std::move(native_view));
  }
}

void SidePanelCoordinatorAndroid::MaybeShowEntryOnTabStripModelChanged(
    SidePanelRegistry* old_contextual_registry,
    SidePanelRegistry* new_contextual_registry) {
  NOTREACHED()
      << "On Android, active tab changes are handled via OnTabSelected().";
}

void SidePanelCoordinatorAndroid::StartOpeningPanel(
    SidePanelEntry* entry,
    const UniqueKey& unique_key,
    bool suppress_animations,
    std::unique_ptr<SidePanelNativeViewAndroid> native_view) {
  SPLOG("StartOpeningPanel - suppress_animations: " << suppress_animations);
  state_ = SidePanelState::kOpening;
  SetCurrentKey(unique_key);
  entry->OnEntryShown();

  // We need to cache the `native_view` here after its internal Java View has
  // been populated into the UI. Otherwise, the `native_view` will be
  // destroyed since `entry->GetContent()` std::moved it. The underlying Java
  // View will still be alive, since it's in the View hierarchy. Without
  // caching the `native_view`, a new Java View will be created for the same
  // entry in cases like switching tabs.
  //
  // Note that this is slightly different from the WML `SidePanelCoordinator`.
  // On WML, when the View is being shown on the UI, the ownership of the View
  // is transferred to the UI and the cache in `SidePanelEntry` is empty.
  // When the View is removed from the UI, it'll be put back into the cache.
  std::u16string_view title = SidePanelUtil::GetTitleText(entry, browser());

  JNIEnv* env = AttachCurrentThread();
  Java_SidePanelCoordinatorAndroidBridge_startOpeningPanel(
      env, java_coordinator(), browser()->GetProfile(), native_view->view(),
      native_view->back_press_delegate(), title,
      GetHeaderIconBitmap(entry, browser()), entry->should_show_header(),
      GetPersistedPanelWidthDp(*entry), suppress_animations);
  entry->CacheView(std::move(native_view));
}

void SidePanelCoordinatorAndroid::FinishOpeningPanel() {
  SPLOG("FinishOpeningPanel");
  CHECK(state_ == SidePanelState::kOpening)
      << "Should only call FinishOpeningPanel() when side panel is opening.";
  state_ = SidePanelState::kShown;
}

void SidePanelCoordinatorAndroid::StartClosingPanel(
    SidePanelEntryHideReason hide_reason,
    bool suppress_animations) {
  SPLOG("StartClosingPanel - hide_reason: " << ToString(hide_reason)
                                            << ", suppress_animations: "
                                            << suppress_animations);

  state_ = SidePanelState::kClosing;
  SidePanelEntry* entry = GetEntryForCurrentKeyNonNull();
  entry->OnEntryWillHide(hide_reason);
  pending_panel_close_reason_ = hide_reason;

  // We need to explicitly reset the active entry for the "close side panel"
  // case.
  //
  // Context as of Apr 15, 2026:
  //
  // `SidePanelRegistry` observes all its `SidePanelEntries` via
  // `SidePanelEntryObserver`.
  //
  // For the "open side panel" case, the active entry is set via
  // `SidePanelEntry::OnEntryShown()` -> `SidePanelRegistry::OnEntryShown()`.
  //
  // For the "close side panel" case, `SidePanelRegistry` doesn't implement
  // `SidePanelEntryObserver::OnEntryHidden()`, so
  // `SidePanelEntry::OnEntryHidden()` can't reset the active entry.
  if (auto* contextual_registry = GetActiveContextualRegistry()) {
    contextual_registry->ResetActiveEntry();
  }
  if (auto* window_registry = SidePanelRegistry::From(browser())) {
    window_registry->ResetActiveEntry();
  }
  ClearCachedEntryViews();

  Java_SidePanelCoordinatorAndroidBridge_startClosingPanel(
      AttachCurrentThread(), java_coordinator(), browser()->GetProfile(),
      suppress_animations);
}

void SidePanelCoordinatorAndroid::FinishClosingPanel() {
  SPLOG("FinishClosingPanel");
  CHECK(state_ == SidePanelState::kClosing)
      << "Should only call FinishClosingPanel() when side panel is closing.";

  SidePanelEntry* entry = GetEntryForCurrentKeyNonNull();

  SetCurrentKey(/*new_key=*/std::nullopt);

  // Now that the animation has completed, we can update our local state to be
  // closed, and trigger the entry hidden callbacks.
  if (pending_panel_close_reason_) {
    entry->OnEntryHidden(*pending_panel_close_reason_);
    pending_panel_close_reason_ = std::nullopt;

    SidePanelMetrics::RecordSidePanelClosed(opened_timestamp());
  }

  state_ = SidePanelState::kClosed;
}

void SidePanelCoordinatorAndroid::StartReplacingPanelContent(
    SidePanelEntry* new_entry,
    const UniqueKey& new_key,
    SidePanelOpenTrigger open_trigger,
    std::unique_ptr<SidePanelNativeViewAndroid> native_view) {
  SPLOG("StartReplacingPanelContent.");

  // Always clear the current tab's active entry before replacing the current
  // entry.
  //
  // This implements requirements for cross-registry entry replacement:
  //
  // (a) If a window-scoped entry replaces a tab-scoped entry, the tab-scoped
  // entry should become _inactive_.
  //
  // (b) If a tab-scoped entry replaces a window-scoped entry, the window-scoped
  // entry should remain _active_.
  //
  // (c) If a tab-scoped entry replaces another tab-scoped entry in a different
  // tab, StartReplacingPanelContent() is called _after_ the active tab has
  // changed, so clearing the active entry for the new active tab's registry is
  // fine: the new entry will be set as the new tab's active entry when
  // `OnEntryShown()` is called below.
  //
  // Please see https://crbug.com/508402076#comment5 for more details on
  // cross-registry entry replacement.
  //
  // Note that this _doesn't_ break same-registry entry replacement:
  //
  // (a) If both the old entry and the new entry belong to the same tab-scoped
  // registry, the new entry's `OnEntryShown()` function will set the new entry
  // as the active entry.
  //
  // (b) If both the old entry and the new entry belong to the same
  // window-scoped registry, clearing the active entry for the active tab's
  // registry is a no-op.
  if (auto* contextual_registry = GetActiveContextualRegistry()) {
    contextual_registry->ResetActiveEntry();
  }

  UniqueKey current_key = GetCurrentKeyNonNull();
  SidePanelEntry* entry_to_replace = GetEntryForUniqueKey(current_key);
  CHECK(entry_to_replace) << "No SidePanelEntry to replace";

  // The existing panel may have been loading, so we should cancel any load
  // methods as well.
  waiter()->ResetLoadingEntryIfNecessary();

  // The existing panel will receive a hidden event, which needs a reason.
  auto hide_reason = SidePanelEntryHideReason::kReplaced;
  if (open_trigger == SidePanelOpenTrigger::kTabChanged) {
    hide_reason = SidePanelEntryHideReason::kBackgrounded;
  }

  pending_replaced_entry_ = PendingReplacedEntry{.key = current_key,
                                                 .entry = entry_to_replace,
                                                 .hide_reason = hide_reason};

  entry_to_replace->OnEntryWillHide(hide_reason);

  // Set key before replacing the current entry.
  SetCurrentKey(new_key);
  new_entry->OnEntryShown();

  // Similar to StartOpeningPanel(), we need to cache the `native_view` here.
  //
  // Note: we don't clear the cached View for `current_entry`,
  // regardless of `hide_reason`. This mirrors the WML
  // `SidePanelCoordinator` behavior.
  std::u16string_view title = SidePanelUtil::GetTitleText(new_entry, browser());

  JNIEnv* env = AttachCurrentThread();
  Java_SidePanelCoordinatorAndroidBridge_startReplacingPanelContent(
      env, java_coordinator(), browser()->GetProfile(), native_view->view(),
      native_view->back_press_delegate(), title,
      GetHeaderIconBitmap(new_entry, browser()),
      new_entry->should_show_header(), GetPersistedPanelWidthDp(*new_entry));
  new_entry->CacheView(std::move(native_view));
}

void SidePanelCoordinatorAndroid::CompletePendingUiChanges() {
  Java_SidePanelCoordinatorAndroidBridge_endAnimations(AttachCurrentThread(),
                                                       java_coordinator());
  CHECK(state_ == SidePanelState::kClosed || state_ == SidePanelState::kShown)
      << "Side panel should be in a stable state after ending all animations.";

  CompletePendingContentReplacement();
}

void SidePanelCoordinatorAndroid::CompletePendingContentReplacement() {
  if (pending_replaced_entry_) {
    Java_SidePanelCoordinatorAndroidBridge_completePendingContentReplacement(
        AttachCurrentThread(), java_coordinator(), browser()->GetProfile());
    CHECK(!pending_replaced_entry_)
        << "Pending replaced entry should be cleared after completing "
           "content replacement.";
  }
}

void SidePanelCoordinatorAndroid::CompletePendingUiChangesForTab(
    TabAndroid* tab) {
  std::optional<UniqueKey> key = current_key();
  bool is_animating_entry_for_tab = key &&
                                    key->tab_handle == tab->GetHandle() &&
                                    (state_ == SidePanelState::kOpening ||
                                     state_ == SidePanelState::kClosing);
  bool is_pending_replaced_entry_for_tab =
      pending_replaced_entry_ &&
      pending_replaced_entry_->key.tab_handle == tab->GetHandle();
  if (is_animating_entry_for_tab || is_pending_replaced_entry_for_tab) {
    CompletePendingUiChanges();
  }
}

void SidePanelCoordinatorAndroid::ClearCachedEntryViews(
    bool include_active_entry) {
  if (auto* window_registry = SidePanelRegistry::From(browser())) {
    window_registry->ClearCachedEntryViews(include_active_entry);
  }

  if (auto* tab_list = TabListInterface::From(browser())) {
    for (tabs::TabInterface* tab : tab_list->GetAllTabs()) {
      if (auto* registry = SidePanelRegistry::From(tab)) {
        registry->ClearCachedEntryViews(include_active_entry);
      }
    }
  }
}

ScopedJavaLocalRef<jobject> SidePanelCoordinatorAndroid::java_coordinator()
    const {
  ScopedJavaLocalRef<jobject> local_ref =
      java_coordinator_.get(AttachCurrentThread());

  CHECK(local_ref) << "Java SidePanelCoordinatorAndroid is the sole owner of "
                      "C++ SidePanelCoordinatorAndroid, so the Java object "
                      "shouldn't be destroyed before the C++ object";
  return local_ref;
}

SidePanelUIBase::UniqueKey SidePanelCoordinatorAndroid::GetCurrentKeyNonNull()
    const {
  std::optional<UniqueKey> key = current_key();
  CHECK(key) << "Current entry key is expected to exist.";
  return *key;
}

SidePanelEntry* SidePanelCoordinatorAndroid::GetEntryForCurrentKeyNonNull()
    const {
  SidePanelEntry* entry = GetEntryForUniqueKey(GetCurrentKeyNonNull());
  CHECK(entry) << "SidePanelEntry is expected to exist.";
  return entry;
}

std::optional<int32_t> SidePanelCoordinatorAndroid::GetPersistedPanelWidthDp(
    const SidePanelEntry& entry) const {
  // Persisted widths only apply while manual resizing is enabled.
  if (!Java_SidePanelResizeManager_isManualResizeEnabled(
          AttachCurrentThread())) {
    return std::nullopt;
  }

  const base::DictValue& widths =
      browser()->GetProfile()->GetPrefs()->GetDict(prefs::kSidePanelIdToWidth);
  return widths.FindInt(SidePanelEntryIdToString(entry.key().id()));
}

std::optional<SidePanelCoordinatorAndroid::ShowableKey>
SidePanelCoordinatorAndroid::GetKeyToShow(TabAndroid* tab) const {
  CHECK(tab);

  // A closing tab should never show the side panel.
  //
  // The check here prevents any calls (such as `HasContentToShow()`) from
  // incorrectly finding an entry when the given tab is closing.
  //
  // For example, Java `SideUiCoordinatorImpl#updateUiInternal()` calls
  // `HasContentToShow()`, and `updateUiInternal()` can be triggered by top
  // controls' height changes during tab closure. In this case, we may still
  // have an active window-scoped `SidePanelEntry`, or a deferred entry for the
  // given `tab` (to support undo "close all tabs" in Grid Tab Switcher).
  if (tab->IsClosing()) {
    SPLOG("GetKeyToShow - tab is closing, returning nullopt");
    return std::nullopt;
  }

  // Check if the tab has an active tab-scoped entry.
  if (auto* tab_scoped_registry = SidePanelRegistry::From(tab)) {
    if (auto active_entry = tab_scoped_registry->GetActiveEntry()) {
      SPLOG("GetKeyToShow - returning tab-scoped entry ("
            << (*active_entry)->key().ToString() << ")");
      return ShowableKey{
          .key = UniqueKey{tab->GetHandle(), (*active_entry)->key()},
          .deferred_reason = std::nullopt};
    }
  }

  // Check if there is an active window-scoped entry.
  if (auto* window_scoped_registry = SidePanelRegistry::From(browser())) {
    if (auto active_entry = window_scoped_registry->GetActiveEntry()) {
      SPLOG("GetKeyToShow - returning window-scoped entry ("
            << (*active_entry)->key().ToString() << ")");
      return ShowableKey{
          .key = UniqueKey{/*tab_handle=*/std::nullopt, (*active_entry)->key()},
          .deferred_reason = std::nullopt};
    }
  }

  // We shouldn't check whether there is a deferred entry for `kClosing`
  // (unlike `kClosed`).
  //
  // This is because a deferred entry is added before `Close()`, so by the
  // time the state is `kClosing`, a deferred entry already exists.
  // For the side panel to be closed, we have to return `std::nullopt` without
  // checking whether there is a deferred entry.
  if (state_ == SidePanelState::kClosing) {
    SPLOG("GetKeyToShow - side panel is closing, returning nullopt");
    return std::nullopt;
  }

  // Check if there is a deferred entry for this tab or window.
  // This handles cases where a side panel was hidden due to constraints like
  // insufficient space.
  if (auto deferred_entry =
          deferred_entry_tracker_.GetTabOrWindowScopedEntry(tab->GetHandle())) {
    SPLOG("GetKeyToShow - returning deferred entry "
          << deferred_entry->key.key.ToString());
    return ShowableKey{.key = deferred_entry->key,
                       .deferred_reason = deferred_entry->reason};
  }

  SPLOG("GetKeyToShow - no entry found");
  return std::nullopt;
}

// ----------------------------------------------------------------------------
// Methods called from Java via SidePanelCoordinatorAndroidBridge.Natives:
// ----------------------------------------------------------------------------

// static
static int64_t JNI_SidePanelCoordinatorAndroidBridge_Create(
    JNIEnv* env,
    JavaRef<jobject> caller,
    BrowserWindowInterface* browser_window) {
  SPLOG(
      "JNI_SidePanelCoordinatorAndroidBridge_Create - ptr: " << browser_window);
  return reinterpret_cast<intptr_t>(
      new SidePanelCoordinatorAndroid(env, caller, browser_window));
}

DEFINE_JNI(SidePanelCoordinatorAndroidBridge)
