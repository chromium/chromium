// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tabmodel.undo;

import androidx.annotation.IntDef;

import org.chromium.base.lifetime.LifetimeAssert;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.tab.TabId;
import org.chromium.chrome.browser.tab.TabRestoreEntryId;
import org.chromium.chrome.browser.tabmodel.TabClosingSource;
import org.chromium.chrome.browser.tabmodel.TabList;
import org.chromium.components.tab_groups.TabGroupId;

import java.lang.annotation.Retention;
import java.lang.annotation.RetentionPolicy;
import java.util.ArrayList;
import java.util.Collections;
import java.util.HashMap;
import java.util.List;
import java.util.Map;

/**
 * A snapshot of the state required to show the undo snackbar. Data fields are immutable, and an
 * optional one-shot UI-thread cleanup runnable can be attached for deferred resource disposal when
 * the undo bar is dismissed without restoring.
 */
@NullMarked
public final class UndoClosureSnapshot {
    /** The kind of closure event a snapshot was captured from. */
    @IntDef({ClosureKind.TAB_MODEL, ClosureKind.ARCHIVED})
    @Retention(RetentionPolicy.SOURCE)
    public @interface ClosureKind {
        /**
         * Tabs and tab groups (including hidden synced tab groups) closed from a regular or
         * incognito {@code TabModel}.
         */
        int TAB_MODEL = 0;

        /**
         * Archived tabs and archived tab groups closed from the Archived Tabs dialog ({@code
         * SavedTabGroupUndoBarController}).
         */
        int ARCHIVED = 1;
    }

    /** Represents a closed tab captured at close time. */
    public static final class ClosedTab {
        /** The identifier of the closed tab. */
        public final @TabId int id;

        /** The title of the closed tab. */
        public final String title;

        /** The identifier of the tab group this tab belonged to, if any. */
        public final @Nullable TabGroupId groupId;

        /**
         * The index of the tab within its tab group prior to closure, or {@link
         * TabList#INVALID_TAB_INDEX} if unknown or ungrouped. Only populated by a pre-removal
         * capture.
         */
        public final int indexInGroup;

        /**
         * The index of the tab in the model prior to closure, or {@link TabList#INVALID_TAB_INDEX}
         * when not populated by a pre-removal capture.
         */
        public final int modelIndex;

        /** Whether the tab was pinned prior to closure. */
        public final boolean pinned;

        /**
         * Whether the tab was selected prior to closure. Only populated by a pre-removal capture.
         */
        public final boolean wasSelected;

        /**
         * Constructs a closed tab representation.
         *
         * @param id The identifier of the closed tab.
         * @param title The title of the closed tab.
         * @param groupId The identifier of the tab group this tab belonged to, or null if
         *     ungrouped.
         * @param indexInGroup The index of the tab within its tab group prior to closure, or {@link
         *     TabList#INVALID_TAB_INDEX} if unknown or ungrouped.
         * @param modelIndex The index of the tab in the model prior to closure.
         * @param pinned Whether the tab was pinned prior to closure.
         * @param wasSelected Whether the tab was selected prior to closure.
         */
        public ClosedTab(
                @TabId int id,
                String title,
                @Nullable TabGroupId groupId,
                int indexInGroup,
                int modelIndex,
                boolean pinned,
                boolean wasSelected) {
            this.id = id;
            this.title = title;
            this.groupId = groupId;
            this.indexInGroup = indexInGroup;
            this.modelIndex = modelIndex;
            this.pinned = pinned;
            this.wasSelected = wasSelected;
        }
    }

    /** Represents a tab group captured at close time. */
    public static final class GroupData {
        /** The title of the closed tab group. */
        public final @Nullable String title;

        /** The color of the closed tab group. */
        public final int color;

        /** Whether the closed tab group was collapsed. */
        public final boolean collapsed;

        /** Whether the closed tab group was hiding. */
        public final boolean isHiding;

        /** Whether the closed tab group survives in the comprehensive model. */
        public final boolean survivesInModel;

        /**
         * The sync identifier of the group in {@code TabGroupSyncService} if synced, or {@code
         * null} for local-only groups.
         */
        public final @Nullable String savedTabGroupSyncId;

        /**
         * Constructs a closed tab group representation.
         *
         * @param title The title of the closed tab group.
         * @param color The color of the closed tab group.
         * @param collapsed Whether the closed tab group was collapsed.
         * @param isHiding Whether the closed tab group was hiding.
         * @param survivesInModel Whether the closed tab group survives in the comprehensive model.
         * @param savedTabGroupSyncId The sync identifier of the group if synced, or {@code null}
         *     for local-only groups.
         */
        public GroupData(
                @Nullable String title,
                int color,
                boolean collapsed,
                boolean isHiding,
                boolean survivesInModel,
                @Nullable String savedTabGroupSyncId) {
            this.title = title;
            this.color = color;
            this.collapsed = collapsed;
            this.isHiding = isHiding;
            this.survivesInModel = survivesInModel;
            this.savedTabGroupSyncId = savedTabGroupSyncId;
        }

        /**
         * Returns whether this group represents a whole hiding synced tab group that can be
         * reopened from {@code TabGroupSyncService} on undo.
         */
        public boolean isReopenableHiddenGroup() {
            return isHiding && !survivesInModel && savedTabGroupSyncId != null;
        }
    }

    /** The kind of closure event this snapshot was captured from. */
    public final @ClosureKind int kind;

    /** The list of tabs captured in this snapshot. */
    public final List<ClosedTab> tabs;

    /** A mapping from group identifiers to their state for the groups involved in this snapshot. */
    public final Map<TabGroupId, GroupData> groups;

    /** Whether tab group sync is enabled for the profile. */
    public final boolean isTabGroupSyncEnabled;

    /** Whether all tabs in the model were closed in this event. */
    public final boolean isAllTabs;

    /** The list of saved tab group sync identifiers closed in this event. */
    public final List<String> savedTabGroupSyncIds;

    /**
     * The saved group's title (empty if it has none), or null if the sync service is unavailable or
     * the group was not found. Only set for {@link ClosureKind#ARCHIVED} snapshots capturing a
     * single saved group. When null, the snackbar shows the generic group count instead of the
     * group's name.
     */
    public final @Nullable String savedGroupTitle;

    /**
     * The number of tabs in the saved tab group, or 0 if the sync service is unavailable or the
     * group was not found. Only meaningful when a single saved group is captured.
     */
    public final int savedGroupTabCount;

    /**
     * The TabRestoreService entry id, or {@link TabRestoreEntryId#INVALID_TAB_RESTORE_ENTRY_ID}
     * when no TabRestoreService entry was saved or when not populated by a pre-removal capture.
     */
    public final @TabRestoreEntryId int entryId;

    /** The UI surface from which the tab closure originated. */
    public final @TabClosingSource int closingSource;

    /**
     * Optional {@link UndoClosureCallback} invoked after the closed tabs are restored on undo,
     * receiving a mapping from pre-close tab IDs to restored tab IDs.
     */
    public final @Nullable UndoClosureCallback undoCallback;

    // UI-thread-only deferred cleanup runnable owned by the undo controller accepting this
    // snapshot, invoked when the undo affordance is dismissed without restoring.
    private @Nullable Runnable mCleanupRunnable;
    private @Nullable LifetimeAssert mCleanupLifetimeAssert;

    // UI-thread-only flag tracking whether an undo controller has queued this snapshot.
    private boolean mIsClaimed;

    /**
     * Constructs a closure snapshot.
     *
     * @param kind The kind of closure event this snapshot represents.
     * @param tabs The list of closed tabs.
     * @param groups The mapping from group identifiers to their state.
     * @param isTabGroupSyncEnabled Whether tab group sync is enabled.
     * @param isAllTabs Whether all tabs were closed.
     * @param savedTabGroupSyncIds The list of closed saved tab group sync identifiers.
     * @param savedGroupTitle The title of the saved group, if applicable.
     * @param savedGroupTabCount The tab count of the saved group, if applicable.
     * @param entryId The TabRestoreService entry id.
     * @param closingSource The UI surface from which the tab closure originated.
     * @param undoCallback Optional callback invoked after the closed tabs are restored on undo.
     */
    private UndoClosureSnapshot(
            @ClosureKind int kind,
            List<ClosedTab> tabs,
            Map<TabGroupId, GroupData> groups,
            boolean isTabGroupSyncEnabled,
            boolean isAllTabs,
            List<String> savedTabGroupSyncIds,
            @Nullable String savedGroupTitle,
            int savedGroupTabCount,
            @TabRestoreEntryId int entryId,
            @TabClosingSource int closingSource,
            @Nullable UndoClosureCallback undoCallback) {
        this.kind = kind;
        this.tabs = Collections.unmodifiableList(new ArrayList<>(tabs));
        this.groups = Collections.unmodifiableMap(new HashMap<>(groups));
        this.isTabGroupSyncEnabled = isTabGroupSyncEnabled;
        this.isAllTabs = isAllTabs;
        this.savedTabGroupSyncIds =
                Collections.unmodifiableList(new ArrayList<>(savedTabGroupSyncIds));
        this.savedGroupTitle = savedGroupTitle;
        this.savedGroupTabCount = savedGroupTabCount;
        this.entryId = entryId;
        this.closingSource = closingSource;
        this.undoCallback = undoCallback;
    }

    /**
     * Creates a {@link ClosureKind#TAB_MODEL} snapshot for tabs and tab groups (including hidden
     * synced tab groups) closed from a regular or incognito {@code TabModel}. The archived-only
     * fields are left empty, null or 0.
     *
     * @param tabs The list of closed tabs.
     * @param groups The mapping from group identifiers to their state.
     * @param isTabGroupSyncEnabled Whether tab group sync is enabled.
     * @param isAllTabs Whether all tabs were closed.
     * @param entryId The TabRestoreService entry id.
     * @param closingSource The UI surface from which the tab closure originated.
     * @param undoCallback Optional callback invoked after the closed tabs are restored on undo.
     * @return The created snapshot.
     */
    public static UndoClosureSnapshot forTabModel(
            List<ClosedTab> tabs,
            Map<TabGroupId, GroupData> groups,
            boolean isTabGroupSyncEnabled,
            boolean isAllTabs,
            @TabRestoreEntryId int entryId,
            @TabClosingSource int closingSource,
            @Nullable UndoClosureCallback undoCallback) {
        return new UndoClosureSnapshot(
                ClosureKind.TAB_MODEL,
                tabs,
                groups,
                isTabGroupSyncEnabled,
                isAllTabs,
                /* savedTabGroupSyncIds= */ Collections.emptyList(),
                /* savedGroupTitle= */ null,
                /* savedGroupTabCount= */ 0,
                entryId,
                closingSource,
                undoCallback);
    }

    /**
     * Creates a {@link ClosureKind#ARCHIVED} snapshot for archived tabs and archived tab groups
     * closed from the Archived Tabs dialog ({@code SavedTabGroupUndoBarController}). The
     * tab-model-only fields are left empty or false.
     *
     * @param tabs The list of closed archived tabs.
     * @param savedTabGroupSyncIds The list of closed archived saved tab group sync identifiers.
     * @param savedGroupTitle The title of the archived saved group, if applicable.
     * @param savedGroupTabCount The tab count of the archived saved group, if applicable.
     * @param entryId The TabRestoreService entry id.
     * @return The created snapshot.
     */
    public static UndoClosureSnapshot forArchived(
            List<ClosedTab> tabs,
            List<String> savedTabGroupSyncIds,
            @Nullable String savedGroupTitle,
            int savedGroupTabCount,
            @TabRestoreEntryId int entryId) {
        return new UndoClosureSnapshot(
                ClosureKind.ARCHIVED,
                tabs,
                /* groups= */ Collections.emptyMap(),
                /* isTabGroupSyncEnabled= */ false,
                /* isAllTabs= */ false,
                savedTabGroupSyncIds,
                savedGroupTitle,
                savedGroupTabCount,
                entryId,
                /* closingSource= */ TabClosingSource.UNKNOWN,
                /* undoCallback= */ null);
    }

    /**
     * Returns whether this snapshot contains at least one whole hiding synced tab group that can be
     * reopened on undo.
     */
    public boolean hasReopenableHiddenGroups() {
        for (GroupData groupData : groups.values()) {
            if (groupData.isReopenableHiddenGroup()) {
                return true;
            }
        }
        return false;
    }

    /** Returns whether any tab in this snapshot was selected prior to closure. */
    public boolean hasSelectedTab() {
        for (ClosedTab tab : tabs) {
            if (tab.wasSelected) {
                return true;
            }
        }
        return false;
    }

    /**
     * Attaches a one-shot UI-thread cleanup runnable for deferred resource disposal if this
     * snapshot is dismissed without restoring. Must only be called once per snapshot.
     *
     * @param cleanupRunnable The deferred cleanup runnable.
     */
    public void setCleanupRunnable(Runnable cleanupRunnable) {
        assert mCleanupRunnable == null && mCleanupLifetimeAssert == null;
        mCleanupRunnable = cleanupRunnable;
        mCleanupLifetimeAssert = LifetimeAssert.create(this);
    }

    /**
     * Disarms any attached deferred cleanup runnable without running it. Must be called on the UI
     * thread.
     */
    public void cancelCleanup() {
        clearCleanupRunnable();
    }

    /**
     * Runs and clears any attached deferred cleanup runnable. Safe to call multiple times;
     * subsequent calls are no-ops. Must be called on the UI thread.
     */
    public void cleanup() {
        Runnable cleanup = clearCleanupRunnable();
        if (cleanup != null) {
            cleanup.run();
        }
    }

    /**
     * Marks this snapshot as claimed once queued by an undo controller. Controllers sharing a
     * profile-scoped {@code TabModel} mark a snapshot claimed once queued so other controllers
     * holding a pending reference do not run {@link #cleanup()} prematurely. Must be called on the
     * UI thread.
     */
    public void claim() {
        mIsClaimed = true;
    }

    /**
     * Returns whether an undo controller sharing a profile-scoped {@code TabModel} has already
     * claimed and queued this snapshot, so other controllers holding a pending reference do not run
     * {@link #cleanup()} prematurely.
     */
    public boolean isClaimed() {
        return mIsClaimed;
    }

    /**
     * Transfers any attached deferred cleanup runnable and its lifetime ownership to {@code target}
     * without running it. Must be called on the UI thread.
     *
     * @param target The snapshot receiving cleanup ownership.
     */
    void transferCleanupTo(UndoClosureSnapshot target) {
        if (mCleanupRunnable == null) return;
        assert target.mCleanupRunnable == null && target.mCleanupLifetimeAssert == null;
        target.mCleanupRunnable = mCleanupRunnable;
        target.mCleanupLifetimeAssert = mCleanupLifetimeAssert;
        mCleanupRunnable = null;
        mCleanupLifetimeAssert = null;
    }

    private @Nullable Runnable clearCleanupRunnable() {
        Runnable cleanupRunnable = mCleanupRunnable;
        if (cleanupRunnable == null) return null;
        mCleanupRunnable = null;
        // Keep mCleanupLifetimeAssert non-null so setCleanupRunnable() rejects re-arming.
        LifetimeAssert.destroy(mCleanupLifetimeAssert);
        return cleanupRunnable;
    }
}
