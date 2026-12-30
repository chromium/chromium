// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.components.tab_group_sync;

import org.jni_zero.CalledByNative;
import org.jni_zero.JNINamespace;
import org.jni_zero.JniType;
import org.jni_zero.NativeMethods;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.components.tab_groups.TabGroupId;
import org.chromium.url.GURL;

/**
 * Java counterpart to the C++ TabGroupSyncConversionsBridge class. This class has no public members
 * or methods and is meant as a private factory to build {@link SavedTabGroup} instances.
 */
@JNINamespace("tab_groups")
@NullMarked
public class TabGroupSyncConversionsBridge {
    @CalledByNative
    private static void toNativeSavedTabGroup(
            long nativeSavedTabGroup, SavedTabGroup savedTabGroup) {
        // Set visuals on the native group based on the Java group.
        TabGroupSyncConversionsBridgeJni.get()
                .updateVisualData(
                        nativeSavedTabGroup,
                        savedTabGroup.localId,
                        savedTabGroup.title,
                        savedTabGroup.color);

        // Add tabs to the native group.
        for (int i = 0; i < savedTabGroup.savedTabs.size(); i++) {
            SavedTabGroupTab savedTab = savedTabGroup.savedTabs.get(i);
            assert savedTab.localId != null
                    : "Java-to-native conversion expects a non-null local tab ID";
            TabGroupSyncConversionsBridgeJni.get()
                    .addTab(nativeSavedTabGroup, savedTab.localId, savedTab.title, savedTab.url);
        }
    }

    @CalledByNative
    private static SavedTabGroup createGroup(
            @JniType("std::string") String syncId,
            LocalTabGroupId localId,
            @JniType("std::u16string") String title,
            int color,
            long creationTimeMs,
            long updateTimeMs,
            @JniType("std::string") String creatorCacheGuid,
            @JniType("std::string") String lastUpdaterCacheGuid,
            @JniType("std::optional<std::string_view>") @Nullable String collaborationId,
            long archivalTimeMs) {
        SavedTabGroup group = new SavedTabGroup();
        group.syncId = syncId;
        group.localId = localId;
        group.title = title;
        group.color = color;
        assert group.color != -1;
        group.creationTimeMs = creationTimeMs;
        group.updateTimeMs = updateTimeMs;
        group.creatorCacheGuid = creatorCacheGuid;
        group.lastUpdaterCacheGuid = lastUpdaterCacheGuid;
        group.collaborationId = collaborationId;
        group.archivalTimeMs = archivalTimeMs == -1 ? null : Long.valueOf(archivalTimeMs);
        return group;
    }

    @CalledByNative
    private static SavedTabGroupTab createTabAndMaybeAddToGroup(
            @JniType("std::string") String syncId,
            int localId,
            @JniType("std::string") String syncGroupId,
            int position,
            @JniType("GURL") GURL url,
            @JniType("std::u16string") String title,
            long creationTimeMs,
            long updateTimeMs,
            @JniType("std::string") String creatorCacheGuid,
            @JniType("std::string") String lastUpdaterCacheGuid,
            SavedTabGroup group) {
        SavedTabGroupTab tab = new SavedTabGroupTab();
        tab.syncId = syncId;
        tab.localId = localId == -1 ? null : localId;
        tab.syncGroupId = syncGroupId;
        tab.position = position == -1 ? null : position;
        tab.url = url;
        tab.title = title;
        tab.creationTimeMs = creationTimeMs;
        tab.updateTimeMs = updateTimeMs;
        tab.creatorCacheGuid = creatorCacheGuid;
        tab.lastUpdaterCacheGuid = lastUpdaterCacheGuid;
        if (group != null) {
            group.savedTabs.add(tab);
        }
        return tab;
    }

    @CalledByNative
    private static LocalTabGroupId createJavaTabGroupId(
            @JniType("tab_groups::TabGroupId") TabGroupId groupId) {
        assert groupId != null;
        return new LocalTabGroupId(groupId);
    }

    @CalledByNative
    private static @JniType("tab_groups::TabGroupId") TabGroupId getNativeTabGroupId(
            LocalTabGroupId tabGroupId) {
        assert tabGroupId != null;
        return tabGroupId.tabGroupId;
    }

    @NativeMethods
    interface Natives {
        void updateVisualData(
                long groupPtr,
                @Nullable LocalTabGroupId localId,
                @JniType("std::optional<std::u16string>") @Nullable String title,
                int color);

        void addTab(
                long groupPtr,
                int tabId,
                @JniType("std::u16string") @Nullable String title,
                @JniType("GURL") @Nullable GURL url);
    }
}
