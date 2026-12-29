// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_ANDROID_TAB_MODEL_TAB_MODEL_JNI_BRIDGE_H_
#define CHROME_BROWSER_UI_ANDROID_TAB_MODEL_TAB_MODEL_JNI_BRIDGE_H_

#include <jni.h>

#include <memory>
#include <optional>
#include <set>
#include <vector>

#include "chrome/browser/flags/android/chrome_session_state.h"
#include "chrome/browser/tabmodel/jni_headers/TabModel_shared_jni.h"
#include "chrome/browser/ui/android/tab_model/tab_model.h"
#include "components/split_tabs/split_tab_id.h"
#include "components/tab_groups/tab_group_id.h"
#include "components/tabs/public/tab_interface.h"
#include "third_party/jni_zero/jni_zero.h"
#include "third_party/jni_zero/system_jni_unchecked_exceptions/ByteBuffer_shared_jni.h"
#include "ui/base/unowned_user_data/scoped_unowned_user_data.h"
#include "url/gurl.h"

class BrowserWindowInterface;
class SessionID;
class TabAndroid;
class TabModelObserverJniBridge;
class TabStripServiceFeature;

namespace content {
class WebContents;
}

// Bridges calls between the C++ and the Java TabModels. Functions in this
// class should do little more than make calls out to the Java TabModel, which
// is what actually stores Tabs.
class TabModelJniBridge : public TabModel {
 public:
  TabModelJniBridge(JNIEnv* env,
                    jni_zero::JavaRef<JTabModel> jobj,
                    Profile* profile,
                    chrome::android::ActivityType activity_type,
                    std::optional<chrome::android::CustomTabProfileType>
                        custom_tab_profile_type,
                    TabModelType tab_model_type);

  TabModelJniBridge(const TabModelJniBridge&) = delete;
  TabModelJniBridge& operator=(const TabModelJniBridge&) = delete;

  ~TabModelJniBridge() override;

  void AssociateWithBrowserWindow(BrowserWindowInterface* browser_window);
  void DissociateWithBrowserWindow();
  void TabAddedToModel(TabAndroid* tab);
  TabAndroid* DuplicateTab(TabAndroid* tab);
  void MoveTabToWindowForTesting(TabAndroid* tab,
                                 BrowserWindowInterface* browser_window,
                                 int new_index);
  bool MoveTabGroupToWindowForTesting(tab_groups::TabGroupId group_id,
                                      BrowserWindowInterface* browser_window,
                                      int new_index);
  void SetMuteSetting(const std::vector<TabAndroid*>& tabs, bool mute);
  int32_t GetNativeSessionId();
  chrome::android::ActivityType GetActivityTypeForTesting();

  // TODO(crbug.com/585322789): Remove if TabListInterface::ReverseSplit() is
  // added.
  void ReverseSplitForTesting(const split_tabs::SplitTabId& split_id);

  // TODO(crbug.com/585322789): Remove once
  // TabListInterface::SetSplitTabVisualData() is added.
  void SetSplitTabVisualDataForTesting(
      const split_tabs::SplitTabId& split_id,
      const split_tabs::SplitTabVisualData& visual_data);

  // TabModel::
  void AddTabListInterfaceObserver(TabListInterfaceObserver* observer) override;
  void RemoveTabListInterfaceObserver(
      TabListInterfaceObserver* observer) override;
  int GetTabCount() const override;
  int GetActiveIndex() const override;
  tabs::TabInterface* GetActiveTab() override;
  std::vector<tabs::TabHandle> GetOrderedMultiSelectedTabs() const override;
  content::WebContents* GetWebContentsAt(int index) const override;
  TabAndroid* GetTabAt(int index) const override;
  bool HasTab(TabAndroid* tab) const override;
  jni_zero::ScopedJavaLocalRef<JTabModel> GetJavaObject() const override;

  void SetActiveIndex(int index) override;
  void ForceCloseAllTabs() override;
  void CloseTabAt(int index) override;
  std::unique_ptr<content::WebContents> DetachWebContents(
      tabs::TabHandle tab) override;

  tabs::TabInterface* CreateTab(
      TabAndroid* parent,
      std::unique_ptr<content::WebContents> web_contents,
      int index,
      TabLaunchType type,
      bool should_pin) override;
  tabs::TabInterface* CreateFrozenTab(
      int index,
      jni_zero::JavaRef<JByteBuffer> web_contents_state_buffer,
      int web_contents_state_version,
      TabLaunchType type,
      bool should_pin) override;
  void HandlePopupNavigation(TabAndroid* parent,
                             NavigateParams* params) override;

  content::WebContents* CreateNewTabForDevTools(const GURL& url,
                                                bool new_window) override;

  // Return true if we are currently restoring sessions asynchronously.
  bool IsSessionRestoreInProgress() const override;

  // Return true if this class is the currently selected in the correspond
  // tab model selector.
  bool IsActiveModel() const override;

  void AddObserver(TabModelObserver* observer) override;
  void RemoveObserver(TabModelObserver* observer) override;

  // Instructs the TabModel to broadcast a notification that all tabs are now
  // loaded from storage.
  void BroadcastSessionRestoreComplete();

  int GetTabCountNavigatedInTimeWindow(
      const base::Time& begin_time,
      const base::Time& end_time) const override;

  void CloseTabsNavigatedInTimeWindow(const base::Time& begin_time,
                                      const base::Time& end_time) override;

  tabs::TabStripCollection* GetTabStripCollection(
      base::PassKey<tabs_api::AndroidTabStripModelAdapter>) override;

  // TODO(crbug.com/415351293): Implement these.
  // TabListInterface implementation.
  void ActivateTab(tabs::TabHandle tab) override;
  tabs::TabInterface* OpenTab(const GURL& url,
                              int index,
                              bool foregrond) override;
  tabs::TabInterface* OpenTab(const GURL& url,
                              int index,
                              TabLaunchType launch_type) override;
  void SetOpenerForTab(tabs::TabHandle target, tabs::TabHandle opener) override;
  tabs::TabInterface* GetOpenerForTab(tabs::TabHandle target) override;
  tabs::TabInterface* InsertWebContentsAt(
      int index,
      std::unique_ptr<content::WebContents> web_contents,
      bool should_pin,
      std::optional<tab_groups::TabGroupId> group) override;
  content::WebContents* DiscardTab(tabs::TabHandle tab) override;
  tabs::TabInterface* DuplicateTab(tabs::TabHandle tab) override;
  tabs::TabInterface* GetTab(int index) override;
  int GetIndexOfTab(tabs::TabHandle tab) override;
  void HighlightTabs(tabs::TabHandle tab_to_activate,
                     const std::set<tabs::TabHandle>& tabs) override;
  std::vector<tabs::TabInterface*> GetHighlightedTabs() override;
  void MoveTab(tabs::TabHandle tab, int index) override;
  void CloseTab(tabs::TabHandle tab) override;
  std::vector<tabs::TabInterface*> GetAllTabs() override;
  void PinTab(tabs::TabHandle tab) override;
  void UnpinTab(tabs::TabHandle tab) override;
  bool ContainsTabGroup(tab_groups::TabGroupId group_id) override;
  std::vector<tab_groups::TabGroupId> ListTabGroups() override;
  std::set<split_tabs::SplitTabId> ListSplits() override;
  std::optional<tab_groups::TabGroupVisualData> GetTabGroupVisualData(
      tab_groups::TabGroupId group_id) override;
  std::optional<split_tabs::SplitTabVisualData> GetSplitTabVisualData(
      split_tabs::SplitTabId split_id) override;
  gfx::Range GetTabGroupTabIndices(tab_groups::TabGroupId group_id) override;
  std::optional<tab_groups::TabGroupId> CreateTabGroup(
      const std::vector<tabs::TabHandle>& tabs) override;
  std::optional<split_tabs::SplitTabId> CreateSplit(
      const std::vector<tabs::TabHandle>& tabs,
      const split_tabs::SplitTabVisualData& visual_data) override;
  void SetTabGroupVisualData(
      tab_groups::TabGroupId group_id,
      const tab_groups::TabGroupVisualData& visual_data) override;
  std::optional<tab_groups::TabGroupId> AddTabsToGroup(
      std::optional<tab_groups::TabGroupId> group_id,
      const std::set<tabs::TabHandle>& tabs) override;
  void Ungroup(const std::set<tabs::TabHandle>& tabs) override;
  void Unsplit(split_tabs::SplitTabId split_id) override;
  bool MoveGroupTo(tab_groups::TabGroupId group_id, int index) override;
  void MoveTabToWindow(tabs::TabHandle tab,
                       SessionID destination_window_id,
                       int destination_index) override;
  bool MoveTabGroupToWindow(tab_groups::TabGroupId group_id,
                            SessionID destination_window_id,
                            int destination_index) override;
  bool IsThisTabListEditable() override;
  bool IsClosingAllTabs() override;

  // Returns a corresponding Java Class object.
  static jclass GetClazz(JNIEnv* env);

  static bool IsTabLaunchedInForeground(TabLaunchType type,
                                        bool is_new_tab_incognito,
                                        bool is_current_model_incognito);

  static TabModel* FromJavaObject(jni_zero::JavaRef<JTabModel> obj);

 private:
  jni_zero::ScopedJavaGlobalWeakRef<JTabModel> java_object_;

  // The observer bridge. This exists as long as there are registered observers.
  // It corresponds to a Java observer that is registered with the corresponding
  // Java TabModelJniBridge.
  std::unique_ptr<TabModelObserverJniBridge> observer_bridge_;

  // Cannot use a conventional member variable because this is initialized after
  // the constructor.
  std::unique_ptr<ui::ScopedUnownedUserData<TabListInterface>>
      scoped_unowned_user_data_;
  std::unique_ptr<TabStripServiceFeature> tab_strip_service_feature_;

  // Whether restored background tabs have already been scheduled with
  // BackgroundTabLoadingPolicy. Duplicate calls to
  // BroadcastSessionRestoreComplete() can only happen in tests.
  bool has_scheduled_restored_tabs_ = false;
};

namespace jni_zero {
template <>
struct FromJniTrait<TabModel*, JTabModel> {
  static TabModel* Convert(JavaRef<JTabModel> j_tab_model) {
    return TabModelJniBridge::FromJavaObject(j_tab_model);
  }
};

template <>
struct ToJniTrait<JTabModel, TabModel> {
  static ScopedJavaLocalRef<JTabModel> Convert(const TabModel& tab_model) {
    return tab_model.GetJavaObject();
  }
};
}  // namespace jni_zero

#endif  // CHROME_BROWSER_UI_ANDROID_TAB_MODEL_TAB_MODEL_JNI_BRIDGE_H_
