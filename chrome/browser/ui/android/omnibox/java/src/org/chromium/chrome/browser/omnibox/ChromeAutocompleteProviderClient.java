// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.omnibox;

import androidx.annotation.VisibleForTesting;

import org.jni_zero.CalledByNative;
import org.jni_zero.JniType;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.components.metrics.OmniboxEventProtosIntDef.PageClassification;
import org.chromium.components.omnibox.PageClassificationUtils;
import org.chromium.url.GURL;

import java.util.ArrayList;
import java.util.Collections;
import java.util.List;

/**
 * Creates the c++ class that provides ChromeAutocompleteProviderClient to access java resources.
 */
@NullMarked
public class ChromeAutocompleteProviderClient {
    /**
     * Holds all eligible tabs along with the subset that currently have pending {@code
     * LoadUrlParams} (e.g. lazy-loaded background tabs with an unnavigated WebContents or synced
     * tabs updated via {@code discardAndAppendPendingNavigation()}).
     */
    static final class EligibleTabs {
        private final List<Tab> mTabs;
        private final @Nullable List<Tab> mPendingLoadTabs;
        private final @Nullable List<GURL> mPendingLoadUrls;

        EligibleTabs(
                List<Tab> tabs,
                @Nullable List<Tab> pendingLoadTabs,
                @Nullable List<GURL> pendingLoadUrls) {
            mTabs = tabs;
            mPendingLoadTabs = pendingLoadTabs;
            mPendingLoadUrls = pendingLoadUrls;
        }

        @CalledByNative
        @JniType("std::vector<TabAndroid*>")
        List<Tab> getTabs() {
            return mTabs;
        }

        @CalledByNative
        boolean hasPendingLoadTabs() {
            return mPendingLoadTabs != null && !mPendingLoadTabs.isEmpty();
        }

        @CalledByNative
        @JniType("std::vector<TabAndroid*>")
        List<Tab> getPendingLoadTabs() {
            return mPendingLoadTabs != null ? mPendingLoadTabs : Collections.emptyList();
        }

        @CalledByNative
        @JniType("std::vector<GURL>")
        List<GURL> getPendingLoadUrls() {
            return mPendingLoadUrls != null ? mPendingLoadUrls : Collections.emptyList();
        }
    }

    @CalledByNative
    @VisibleForTesting
    // Returns all eligible tabs for the android tab matcher. For most {@link PageClassification}s
    // this is all hidden tabs, but for PageClassification.ANDROID_HUB and
    // PageClassification.ANDROID_TAB_SEARCH_OVERLAY, they include all tabs.
    static EligibleTabs getAllEligibleTabs(
            @JniType("std::vector<TabModel*>") List<@Nullable TabModel> tabModels,
            @PageClassification int pageClassification,
            int activeTabId) {
        List<Tab> tabs = new ArrayList<>();
        List<Tab> pendingLoadTabs = null;
        List<GURL> pendingLoadUrls = null;
        boolean includeActiveTab = PageClassificationUtils.isHubOrTabSearch(pageClassification);
        for (TabModel tabModel : tabModels) {
            if (tabModel == null) continue;

            for (Tab tab : tabModel) {
                if ((includeActiveTab || tab.getId() != activeTabId) && tab.isInitialized()) {
                    tabs.add(tab);
                    if (tab.getPendingLoadParams() != null) {
                        if (pendingLoadTabs == null || pendingLoadUrls == null) {
                            pendingLoadTabs = new ArrayList<>();
                            pendingLoadUrls = new ArrayList<>();
                        }
                        pendingLoadTabs.add(tab);
                        pendingLoadUrls.add(tab.getUrl());
                    }
                }
            }
        }
        return new EligibleTabs(tabs, pendingLoadTabs, pendingLoadUrls);
    }
}
