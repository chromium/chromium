// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tasks.tab_management;

import static org.chromium.build.NullUtil.assumeNonNull;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabId;
import org.chromium.components.tab_groups.TabGroupId;

import java.util.Objects;

/**
 * Contains an object holding a reference to a tab ID, sync GUID, or tab group ID tied to a
 * selection editor item.
 */
@NullMarked
public class TabListEditorItemSelectionId {
    private final @TabId int mTabId;
    private final @Nullable String mTabGroupSyncId;
    private final @Nullable TabGroupId mTabGroupId;

    /**
     * Only one of tabId, tabGroupSyncId, or tabGroupId may be set.
     *
     * @param tabId The tabId of the selection item or INVALID_TAB_ID if not set.
     * @param tabGroupSyncId The syncId of the selection item or null if not set.
     * @param tabGroupId The tab group ID of the selection item or null if not set.
     */
    private TabListEditorItemSelectionId(
            @TabId int tabId, @Nullable String tabGroupSyncId, @Nullable TabGroupId tabGroupId) {
        mTabId = tabId;
        mTabGroupSyncId = tabGroupSyncId;
        mTabGroupId = tabGroupId;
    }

    /** The tabId cannot be INVALID_TAB_ID. */
    public static TabListEditorItemSelectionId createTabId(@TabId int tabId) {
        assert tabId != Tab.INVALID_TAB_ID;
        return new TabListEditorItemSelectionId(tabId, null, null);
    }

    /** The tabGroupSyncId cannot be null. */
    public static TabListEditorItemSelectionId createTabGroupSyncId(String tabGroupSyncId) {
        assert tabGroupSyncId != null;
        return new TabListEditorItemSelectionId(Tab.INVALID_TAB_ID, tabGroupSyncId, null);
    }

    /** The tabGroupId cannot be null. */
    public static TabListEditorItemSelectionId createTabGroupId(TabGroupId tabGroupId) {
        assert tabGroupId != null;
        return new TabListEditorItemSelectionId(Tab.INVALID_TAB_ID, null, tabGroupId);
    }

    /** Checks whether this object represents a Tab through the associated tabId. */
    public boolean isTabId() {
        return mTabId != Tab.INVALID_TAB_ID;
    }

    /** Checks whether this object represents a Tab Group through the associated syncId. */
    public boolean isTabGroupSyncId() {
        return mTabGroupSyncId != null;
    }

    /** Checks whether this object represents a Tab Group through the associated tabGroupId. */
    public boolean isTabGroupId() {
        return mTabGroupId != null;
    }

    /** Returns the tabId associated with the underlying Tab selection item. */
    public @TabId int getTabId() {
        assert isTabId();
        return mTabId;
    }

    /** Returns the syncId associated with the underlying Tab Group selection item. */
    public @Nullable String getTabGroupSyncId() {
        assert isTabGroupSyncId();
        return mTabGroupSyncId;
    }

    /** Returns the tabGroupId associated with the underlying Tab Group selection item. */
    public TabGroupId getTabGroupId() {
        assert isTabGroupId();
        return assumeNonNull(mTabGroupId);
    }

    @Override
    public boolean equals(Object obj) {
        return (obj instanceof TabListEditorItemSelectionId other)
                && this.mTabId == other.mTabId
                && Objects.equals(this.mTabGroupSyncId, other.mTabGroupSyncId)
                && Objects.equals(this.mTabGroupId, other.mTabGroupId);
    }

    @Override
    public int hashCode() {
        return Objects.hash(this.mTabId, this.mTabGroupSyncId, this.mTabGroupId);
    }
}
