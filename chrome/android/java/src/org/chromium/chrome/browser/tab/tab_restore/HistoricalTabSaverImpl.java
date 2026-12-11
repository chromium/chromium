// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tab.tab_restore;

import android.text.TextUtils;

import androidx.annotation.IntDef;

import org.jni_zero.JNINamespace;
import org.jni_zero.JniType;
import org.jni_zero.NativeMethods;

import org.chromium.base.metrics.RecordHistogram;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabRestoreEntryId;
import org.chromium.chrome.browser.tab.TabStateExtractor;
import org.chromium.chrome.browser.tab.WebContentsState;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.components.embedder_support.util.UrlUtilities;
import org.chromium.components.tab_groups.TabGroupId;
import org.chromium.content_public.browser.LoadUrlParams;
import org.chromium.content_public.browser.NavigationController;
import org.chromium.content_public.browser.NavigationEntry;
import org.chromium.content_public.browser.WebContents;
import org.chromium.url.GURL;

import java.lang.annotation.Retention;
import java.lang.annotation.RetentionPolicy;
import java.nio.ByteBuffer;
import java.util.ArrayList;
import java.util.Collections;
import java.util.List;
import java.util.function.Supplier;

/** Creates historical entries in TabRestoreService. */
@NullMarked
@JNINamespace("historical_tab_saver")
public class HistoricalTabSaverImpl implements HistoricalTabSaver {
    private final List<Supplier<@Nullable TabModel>> mSecondaryTabModelSuppliers =
            new ArrayList<>();
    private final TabModel mTabModel;

    // These values are persisted to logs. Entries should not be renumbered and numeric values
    // should never be reused.
    @IntDef({
        HistoricalSaverCloseType.TAB,
        HistoricalSaverCloseType.GROUP,
        HistoricalSaverCloseType.BULK,
        HistoricalSaverCloseType.COUNT
    })
    @Retention(RetentionPolicy.SOURCE)
    private @interface HistoricalSaverCloseType {
        int TAB = 0;
        int GROUP = 1;
        int BULK = 2;
        int COUNT = 3;
    }

    /**
     * @param tabModel The model from which tabs are being saved.
     */
    public HistoricalTabSaverImpl(TabModel tabModel) {
        mTabModel = tabModel;
    }

    // HistoricalTabSaver implementation.

    @Override
    public void destroy() {
        mSecondaryTabModelSuppliers.clear();
    }

    @Override
    public void addSecondaryTabModelSupplier(Supplier<@Nullable TabModel> tabModelSupplier) {
        if (!mSecondaryTabModelSuppliers.contains(tabModelSupplier)) {
            mSecondaryTabModelSuppliers.add(tabModelSupplier);
        }
    }

    @Override
    public void removeSecondaryTabModelSupplier(Supplier<@Nullable TabModel> tabModelSupplier) {
        mSecondaryTabModelSuppliers.remove(tabModelSupplier);
    }

    @Override
    public @TabRestoreEntryId int createHistoricalTab(Tab tab) {
        if (!shouldSave(tab)) return INVALID_TAB_RESTORE_ENTRY_ID;

        return createHistoricalTabInternal(tab);
    }

    @Override
    public @TabRestoreEntryId int createHistoricalTabOrGroup(HistoricalEntry entry) {
        return createHistoricalBulkClosure(Collections.singletonList(entry));
    }

    @Override
    public @TabRestoreEntryId int createHistoricalBulkClosure(List<HistoricalEntry> entries) {
        // Filter out any invalid entire and tabs.
        List<HistoricalEntry> validEntries = getValidatedEntries(entries);
        if (validEntries.isEmpty()) return INVALID_TAB_RESTORE_ENTRY_ID;

        // If there is only a single valid tab remaining save it individually.
        if (validEntries.size() == 1 && validEntries.get(0).isSingleTab()) {
            return createHistoricalTabInternal(validEntries.get(0).getTabs().get(0));
        }

        int totalTabs = 0;
        int groupCount = 0;
        for (HistoricalEntry entry : validEntries) {
            totalTabs += entry.getTabs().size();
            if (!entry.isSingleTab()) {
                groupCount++;
            }
        }

        // All tabs to be saved - one entry per tab.
        List<Tab> allTabs = new ArrayList<>(totalTabs);
        // Group IDs corresponding to each element of allTabs.
        List<@Nullable TabGroupId> perTabTabGroupId = new ArrayList<>(totalTabs);

        // Distinct group IDs that will be saved - one per group.
        List<TabGroupId> tabGroupIds = new ArrayList<>(groupCount);
        List<String> savedTabGroupIds = new ArrayList<>(groupCount);
        // Titles corresponding to each element in tabGroupIds.
        List<String> groupTitles = new ArrayList<>(groupCount);
        // Colors corresponding to each element in tabGroupIds.
        int[] groupColors = new int[groupCount];

        // Byte buffer associated with WebContentsState per tab by index.
        List<ByteBuffer> byteBuffers = new ArrayList<>(totalTabs);
        // Saved state version of WebContentsState per tab by index.
        int[] savedStateVersions = new int[totalTabs];

        int tabIndex = 0;
        int groupIndex = 0;
        for (HistoricalEntry entry : validEntries) {
            if (entry.isSingleTab()) {
                Tab firstTab = entry.getTabs().get(0);
                WebContentsState tabWebContentsState = getWebContentsState(firstTab);
                allTabs.add(firstTab);
                perTabTabGroupId.add(null);
                byteBuffers.add(tabWebContentsState.buffer());
                savedStateVersions[tabIndex++] = tabWebContentsState.version();
                continue;
            }

            TabGroupId tabGroupId = entry.getTabGroupId();
            assert tabGroupId != null;
            tabGroupIds.add(tabGroupId);
            // TODO(b/336589861): Callers pass no sync id today. Only deleted groups reach here
            // (HistoricalTabModelObserver skips hidden and collaboration groups), and their
            // saved group is already removed, so an id would be stale. Populate this together
            // with a restore that reconnects to the saved group if that filter is lifted.
            String syncId = entry.getSavedTabGroupSyncId();
            savedTabGroupIds.add(syncId == null ? "" : syncId);
            groupTitles.add(entry.getGroupTitle() == null ? "" : entry.getGroupTitle());
            groupColors[groupIndex++] = entry.getGroupColor();
            for (Tab tab : entry.getTabs()) {
                WebContentsState tabWebContentsState = getWebContentsState(tab);
                allTabs.add(tab);
                perTabTabGroupId.add(tabGroupId);
                byteBuffers.add(tabWebContentsState.buffer());
                savedStateVersions[tabIndex++] = tabWebContentsState.version();
            }
        }

        // If there is only a single entry and more than one tab remaining so this is a group.
        if (validEntries.size() == 1 && !validEntries.get(0).isSingleTab()) {
            RecordHistogram.recordEnumeratedHistogram(
                    "Tabs.RecentlyClosed.HistoricalSaverCloseType",
                    HistoricalSaverCloseType.GROUP,
                    HistoricalSaverCloseType.COUNT);
            return HistoricalTabSaverImplJni.get()
                    .createHistoricalGroup(
                            mTabModel,
                            tabGroupIds.get(0),
                            savedTabGroupIds.get(0),
                            groupTitles.get(0),
                            groupColors[0],
                            allTabs,
                            byteBuffers,
                            savedStateVersions);
        }

        RecordHistogram.recordEnumeratedHistogram(
                "Tabs.RecentlyClosed.HistoricalSaverCloseType",
                HistoricalSaverCloseType.BULK,
                HistoricalSaverCloseType.COUNT);
        return HistoricalTabSaverImplJni.get()
                .createHistoricalBulkClosure(
                        mTabModel,
                        tabGroupIds,
                        savedTabGroupIds,
                        groupTitles,
                        groupColors,
                        perTabTabGroupId,
                        allTabs,
                        byteBuffers,
                        savedStateVersions);
    }

    private @TabRestoreEntryId int createHistoricalTabInternal(Tab tab) {
        RecordHistogram.recordEnumeratedHistogram(
                "Tabs.RecentlyClosed.HistoricalSaverCloseType",
                HistoricalSaverCloseType.TAB,
                HistoricalSaverCloseType.COUNT);
        // Index will be available for non-undoable closures as the tab is removed from the model
        // after. Undoable closures are removed from the model earlier so the index will be -1.
        int index = mTabModel.indexOf(tab);
        WebContentsState state = getWebContentsState(tab);
        return HistoricalTabSaverImplJni.get()
                .createHistoricalTab(tab, index, state.buffer(), state.version());
    }

    /**
     * Checks that the tab has a valid URL for saving. This requires the URL to exist and it cannot
     * be incognito.
     */
    private boolean shouldSave(Tab tab) {
        if (tab.isIncognito()) return false;
        // Check the secondary tab model to see if the tab was moved instead of deleted.
        if (tabIdExistsInSecondaryModel(tab.getId())) return false;

        GURL committedUrlOrFrozenUrl;
        boolean reworkEnabled = ChromeFeatureList.sUndoableTabClosureRework.isEnabled();
        if (reworkEnabled && tab.getPendingLoadParams() != null) {
            committedUrlOrFrozenUrl = tab.getUrl();
        } else if (tab.getWebContents() != null) {
            committedUrlOrFrozenUrl = tab.getWebContents().getLastCommittedUrl();
            if (reworkEnabled && !isValidNonEmptyUrl(committedUrlOrFrozenUrl)) {
                NavigationEntry pendingEntry = getPendingNavigationEntry(tab.getWebContents());
                if (pendingEntry != null) {
                    committedUrlOrFrozenUrl = pendingEntry.getVirtualUrl();
                }
            }
        } else {
            if (tab.getWebContentsState() == null) return false;

            committedUrlOrFrozenUrl = tab.getUrl();
        }

        return isValidNonEmptyUrl(committedUrlOrFrozenUrl);
    }

    private static boolean isValidNonEmptyUrl(@Nullable GURL url) {
        return url != null && url.isValid() && !url.isEmpty();
    }

    private static @Nullable NavigationEntry getPendingNavigationEntry(WebContents webContents) {
        NavigationController controller = webContents.getNavigationController();
        NavigationEntry entry = controller != null ? controller.getVisibleEntry() : null;
        if (entry == null || entry.isInitialEntry()) return null;
        // Restrict uncommitted synthesis to HTTP/HTTPS so renderer-initiated data:/filesystem:
        // pending entries cannot bypass BlockedSchemeNavigationThrottle on restore. Note that
        // uncommitted renderer-initiated HTTP/HTTPS entries on unmodified blank tabs still restore
        // as browser-initiated (is_renderer_initiated = false, no initiator origin /
        // Sec-Fetch-Site: none); check !entry->IsRendererInitiated() natively in a follow-up if
        // that needs to be restricted further.
        if (!UrlUtilities.isHttpOrHttps(entry.getUrl())
                || !UrlUtilities.isHttpOrHttps(entry.getVirtualUrl())) {
            return null;
        }
        return entry;
    }

    private boolean tabIdExistsInSecondaryModel(int tabId) {
        for (Supplier<@Nullable TabModel> tabModelSupplier : mSecondaryTabModelSuppliers) {
            var tabModel = tabModelSupplier.get();
            if (tabModel != null && tabModel.getTabById(tabId) != null) {
                return true;
            }
        }

        return false;
    }

    /**
     * Generate a valid list of {@link HistoricalEntry}s. Filter out {@link Tab}s that do not pass
     * the {@link #shouldSave(Tab)}.
     */
    private List<Tab> getValidatedTabs(List<Tab> tabs) {
        List<Tab> validatedTabs = new ArrayList<>();
        for (Tab tab : tabs) {
            if (!shouldSave(tab)) continue;

            validatedTabs.add(tab);
        }
        return validatedTabs;
    }

    /**
     * Generate a valid list of {@link HistoricalEntry}s. - Filter out {@link Tab}s that do not pass
     * the {@link #shouldSave(Tab)}. - Drop {@link HistoricalEntry} if empty after validation.
     */
    private List<HistoricalEntry> getValidatedEntries(List<HistoricalEntry> entries) {
        List<HistoricalEntry> validatedEntries = new ArrayList<>();
        for (HistoricalEntry entry : entries) {
            List<Tab> validTabs = getValidatedTabs(entry.getTabs());
            if (validTabs.isEmpty()) continue;

            TabGroupId tabGroupId = entry.getTabGroupId();
            if (tabGroupId == null) {
                assert validTabs.size() == 1;
                validatedEntries.add(new HistoricalEntry(validTabs.get(0)));
                continue;
            }
            validatedEntries.add(
                    new HistoricalEntry(
                            tabGroupId,
                            entry.getGroupTitle(),
                            entry.getGroupColor(),
                            validTabs,
                            entry.getSavedTabGroupSyncId()));
        }
        return validatedEntries;
    }

    private static WebContentsState getWebContentsState(Tab tab) {
        WebContentsState tempState = WebContentsState.getTempWebContentsState();
        boolean reworkEnabled = ChromeFeatureList.sUndoableTabClosureRework.isEnabled();
        boolean usePendingLoad = reworkEnabled && tab.getPendingLoadParams() != null;
        WebContents webContents = tab.getWebContents();
        // If WebContents exists and there are no pending load params to synthesize or append,
        // native uses tab->web_contents() directly unless the WebContents is still on its initial
        // blank navigation with a pending entry (e.g. a lazy tab closed before commit).
        if (webContents != null && !usePendingLoad) {
            if (reworkEnabled && !isValidNonEmptyUrl(webContents.getLastCommittedUrl())) {
                NavigationEntry pendingEntry = getPendingNavigationEntry(webContents);
                if (pendingEntry != null) {
                    String title =
                            !TextUtils.isEmpty(tab.getTitle())
                                    ? tab.getTitle()
                                    : pendingEntry.getTitle();
                    WebContentsState state =
                            WebContentsState.createSingleNavigationWebContentsState(
                                    tab.getProfile(),
                                    title,
                                    new LoadUrlParams(pendingEntry.getVirtualUrl()));
                    return (state == null) ? tempState : state;
                }
            }
            return tempState;
        }

        WebContentsState state =
                usePendingLoad
                        ? TabStateExtractor.getWebContentsState(tab)
                        : tab.getWebContentsState();
        return (state == null) ? tempState : state;
    }

    @NativeMethods
    interface Natives {
        @TabRestoreEntryId
        int createHistoricalTab(
                @JniType("TabAndroid*") Tab tab,
                int index,
                ByteBuffer state,
                int savedStateVersion);

        @TabRestoreEntryId
        int createHistoricalGroup(
                @JniType("TabModel*") TabModel model,
                @JniType("tab_groups::TabGroupId") TabGroupId tabGroupId,
                @JniType("std::u16string") String savedTabGroupId,
                @JniType("std::u16string") String title,
                int color,
                @JniType("std::vector<TabAndroid*>") List<Tab> tabs,
                @JniType("std::vector<base::android::ScopedJavaLocalRef<jobject>>")
                        List<ByteBuffer> byteBuffers,
                @JniType("std::vector<int32_t>") int[] savedStateVersions);

        @TabRestoreEntryId
        int createHistoricalBulkClosure(
                @JniType("TabModel*") TabModel model,
                @JniType("std::vector<tab_groups::TabGroupId>") List<TabGroupId> tabGroupIds,
                @JniType("std::vector<std::u16string>") List<String> savedTabGroupIds,
                @JniType("std::vector<std::u16string>") List<String> titles,
                @JniType("std::vector<int>") int[] colors,
                @JniType("std::vector<std::optional<tab_groups::TabGroupId>>")
                        List<@Nullable TabGroupId> perTabTabGroupId,
                @JniType("std::vector<TabAndroid*>") List<Tab> tabs,
                @JniType("std::vector<base::android::ScopedJavaLocalRef<jobject>>")
                        List<ByteBuffer> byteBuffers,
                @JniType("std::vector<int32_t>") int[] savedStateVersions);
    }
}
