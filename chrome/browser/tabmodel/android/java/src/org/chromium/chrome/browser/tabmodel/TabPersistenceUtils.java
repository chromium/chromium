// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tabmodel;

import org.chromium.build.annotations.NullMarked;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabState;
import org.chromium.chrome.browser.tab.TabStateAttributes.DirtinessState;
import org.chromium.chrome.browser.tab.WebContentsState.WebContentsStateMetadata;
import org.chromium.components.embedder_support.util.UrlUtilities;
import org.chromium.url.GURL;

/** Utility class for tab persistence. */
@NullMarked
public class TabPersistenceUtils {
    private TabPersistenceUtils() {}

    /**
     * Returns true if the tab should be skipped when persisting tabs.
     *
     * @param tab The tab to check.
     * @param isRecreating Whether the current activity is recreating.
     */
    public static boolean shouldSkipTab(Tab tab, boolean isRecreating) {
        if (isRecreating || tab.getIsPinned() || tab.getTabGroupId() != null) {
            return false;
        }
        return tab.isNativePage()
                && UrlUtilities.isNtpUrl(tab.getUrl())
                && !tab.canGoBack()
                && !tab.canGoForward();
    }

    /**
     * Returns true if the tab should be skipped when loading persisted tabs.
     *
     * @param tabState The tab state to check.
     */
    public static boolean shouldSkipTab(TabState tabState) {
        // Restrict skipping to chrome-native:// NTPs to conservatively preserve WebUI/overridden
        // chrome:// NTPs (which do not use isNativePage()), and check cheap fields before JNI
        // getMetadata().
        GURL url = tabState.url;
        if (tabState.isPinned || tabState.tabGroupId != null || url == null) {
            return false;
        }
        if (!isNativeNtpUrl(url)) {
            return false;
        }
        if (tabState.contentsState == null) {
            return true;
        }

        WebContentsStateMetadata metadata = tabState.contentsState.getMetadata();
        // Preserve tabs with history, unreadable state buffers, or a non-NTP committed URL
        // (e.g., a pending NTP navigation on a committed web tab).
        return metadata != null
                && metadata.entryCount == 1
                && (url.getSpec().equals(metadata.virtualUrl)
                        || isNativeNtpUrl(new GURL(metadata.virtualUrl)));
    }

    /**
     * Returns true if an {@link DirtinessState#UNTIDY} tab should be saved early (when it is
     * loading its initial non-empty URL and cannot go back).
     *
     * @param tab The tab to check.
     * @param dirtiness The current {@link DirtinessState} of the tab.
     */
    public static boolean shouldSaveUntidyTab(Tab tab, @DirtinessState int dirtiness) {
        return dirtiness == DirtinessState.UNTIDY
                && tab.isLoading()
                && !tab.getUrl().isEmpty()
                && !tab.canGoBack();
    }

    private static boolean isNativeNtpUrl(GURL url) {
        return UrlUtilities.isChromeNativeUrl(url) && UrlUtilities.isNtpUrl(url);
    }
}
