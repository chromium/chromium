// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tab_group_sync;

import static org.chromium.build.NullUtil.assertNonNull;

import org.jni_zero.CalledByNative;
import org.jni_zero.JNINamespace;
import org.jni_zero.JniType;

import org.chromium.build.annotations.NullMarked;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabId;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;
import org.chromium.chrome.browser.tabmodel.TabModelUtils;
import org.chromium.chrome.browser.tabwindow.ProfileTabWindowLookup;
import org.chromium.chrome.browser.tabwindow.TabWindowManager;

import java.util.ArrayList;
import java.util.List;

/**
 * Android implementation for TabGroupSyncDelegate. Owned by native. Internal to {@link
 * TabGroupSyncService} and responsible for being the glue layer between the service and tab model
 * in all windows for its profile. TODO(crbug.com/379699409): Finish implementation.
 */
@NullMarked
@JNINamespace("tab_groups")
public class TabGroupSyncDelegate implements TabWindowManager.Observer {

    /** Convenient wrapper to pass dependencies needed by the delegate from chrome layer. */
    public static class Deps {
        /** For accessing tab models across multiple activities. */
        public final TabWindowManager tabWindowManager;

        /**
         * @param tabWindowManager For accessing tab models across multiple activities.
         */
        public Deps(TabWindowManager tabWindowManager) {
            this.tabWindowManager = tabWindowManager;
        }
    }

    private final TabWindowManager mTabWindowManager;
    private final ProfileTabWindowLookup mProfileTabWindowLookup;

    @CalledByNative
    static TabGroupSyncDelegate create(
            @JniType("Profile*") Profile profile, TabGroupSyncDelegate.Deps delegateDeps) {
        return new TabGroupSyncDelegate(profile, delegateDeps);
    }

    private TabGroupSyncDelegate(Profile profile, TabGroupSyncDelegate.Deps delegateDeps) {
        assert !profile.isOffTheRecord();
        mTabWindowManager = assertNonNull(delegateDeps.tabWindowManager);
        mProfileTabWindowLookup = mTabWindowManager.forProfile(profile);
        mTabWindowManager.addObserver(this);
    }

    @CalledByNative
    void destroy() {
        mTabWindowManager.removeObserver(this);
    }

    @CalledByNative
    @JniType("std::vector<int32_t>")
    int[] getSelectedTabs() {
        // Find selected tabs across all windows for this profile.
        List<Integer> selectedTabIdList = new ArrayList<>();
        for (TabModel tabModel : mProfileTabWindowLookup.getAllTabModels()) {
            int currentTabId = TabModelUtils.getCurrentTabId(tabModel);
            if (currentTabId != Tab.INVALID_TAB_ID) {
                selectedTabIdList.add(currentTabId);
            }
        }

        int[] selectedTabs = new int[selectedTabIdList.size()];
        for (int i = 0; i < selectedTabIdList.size(); i++) {
            selectedTabs[i] = selectedTabIdList.get(i);
        }
        return selectedTabs;
    }

    @CalledByNative
    @JniType("std::u16string")
    String getTabTitle(@TabId int tabId) {
        for (TabModel tabModel : mProfileTabWindowLookup.getAllTabModels()) {
            Tab tab = tabModel.getTabById(tabId);
            if (tab != null) {
                return tab.getTitle();
            }
        }
        return "";
    }

    @Override
    public void onTabModelSelectorAdded(TabModelSelector selector) {
        // TODO(crbug.com/379699409): Implement.
    }
}
