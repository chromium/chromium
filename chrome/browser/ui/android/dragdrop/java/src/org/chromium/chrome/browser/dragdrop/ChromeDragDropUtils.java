// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.dragdrop;

import android.content.Context;
import android.content.Intent;
import android.text.format.DateUtils;

import org.chromium.base.metrics.RecordHistogram;
import org.chromium.base.metrics.RecordUserAction;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.incognito.IncognitoUtils;
import org.chromium.chrome.browser.multiwindow.MultiInstanceOrchestratorFactory;
import org.chromium.chrome.browser.preferences.ChromePreferenceKeys;
import org.chromium.chrome.browser.preferences.ChromeSharedPreferences;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tabmodel.TabGroupMetadata;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;
import org.chromium.ui.dragdrop.DragDropGlobalState;
import org.chromium.ui.dragdrop.DragDropMetricUtils;
import org.chromium.ui.dragdrop.DragDropMetricUtils.DragDropResult;
import org.chromium.ui.dragdrop.DragDropMetricUtils.DragDropType;
import org.chromium.ui.dragdrop.DragDropMetricUtils.UrlIntentSource;
import org.chromium.ui.widget.Toast;

import java.util.Collections;
import java.util.List;
import java.util.function.IntConsumer;
import java.util.function.IntSupplier;

/** Utility class for Chrome drag and drop implementations. */
@NullMarked
public class ChromeDragDropUtils {
    /** An enum to indicate whether the intent is created by link or tab. */
    public static final String EXTRA_URL_DRAG_SOURCE =
            "org.chromium.chrome.browser.url_drag_source";

    private static final int MAX_TAB_OR_GROUP_TEARING_FAILURE_COUNT_PER_DAY = 10;

    /**
     * Records linear histogram Android.DragDrop.TabOrGroup.MaxInstanceFailureCount and saves
     * related SharedPreferences values.
     */
    public static void recordTabOrGroupDragToCreateInstanceFailureCount() {
        var prefs = ChromeSharedPreferences.getInstance();
        // Check the failure count in a day for every unhandled dragged tab or group drop when max
        // instances
        // are open.
        long timestamp =
                prefs.readLong(
                        ChromePreferenceKeys
                                .TAB_OR_GROUP_TEARING_MAX_INSTANCES_FAILURE_START_TIME_MS,
                        0);
        int failureCount =
                prefs.readInt(
                        ChromePreferenceKeys.TAB_OR_GROUP_TEARING_MAX_INSTANCES_FAILURE_COUNT, 0);
        long current = System.currentTimeMillis();

        boolean isNewDay = timestamp == 0 || current - timestamp > DateUtils.DAY_IN_MILLIS;
        if (isNewDay) {
            prefs.writeLong(
                    ChromePreferenceKeys.TAB_OR_GROUP_TEARING_MAX_INSTANCES_FAILURE_START_TIME_MS,
                    current);
            // Reset the count to 0 if it is the start of the next 24-hour period.
            failureCount = 0;
        }

        RecordHistogram.recordExactLinearHistogram(
                "Android.DragDrop.TabOrGroup.MaxInstanceFailureCount",
                failureCount + 1,
                MAX_TAB_OR_GROUP_TEARING_FAILURE_COUNT_PER_DAY + 1);
        prefs.writeInt(
                ChromePreferenceKeys.TAB_OR_GROUP_TEARING_MAX_INSTANCES_FAILURE_COUNT,
                failureCount + 1);
    }

    /**
     * Gets the {@link DragDropType} for dragged data that uses an intent to create a new Chrome
     * instance.
     *
     * @param intent The source intent.
     * @return The {@link DragDropType} of the dragged data.
     */
    public static @DragDropType int getDragDropTypeFromIntent(Intent intent) {
        return switch (intent.getIntExtra(EXTRA_URL_DRAG_SOURCE, UrlIntentSource.UNKNOWN)) {
            case UrlIntentSource.LINK -> DragDropType.LINK_TO_NEW_INSTANCE;
            case UrlIntentSource.TAB_IN_STRIP,
                    UrlIntentSource.TAB_GROUP_IN_STRIP,
                    UrlIntentSource.MULTI_TAB_IN_STRIP ->
                    DragDropType.TAB_STRIP_TO_NEW_INSTANCE;
            default -> DragDropType.UNKNOWN_TO_NEW_INSTANCE;
        };
    }

    /**
     * Handles dropping a single dragged {@link Tab} into a destination window.
     *
     * @param destContext The destination activity context (used for toasts).
     * @param tab The dragged {@link Tab}.
     * @param isTabInGroup Whether the dragged tab belonged to a tab group in the source window.
     * @param destTabModelSelector The destination {@link TabModelSelector}.
     * @param destWindowId The destination window ID.
     * @param dragDropType The {@link DragDropType} to record on success.
     * @param sameModelDestIndexSupplier Computes the insertion index for same-model drops (not
     *     called for cross-model drops, which append to the end of the matching model).
     * @param onSameModelDrop Optional callback run with the destination index after a same-model
     *     reparent (never called for cross-model drops).
     * @return {@code true} if the drop was handled, {@code false} if rejected (for example,
     *     cross-model drop while incognito opens as a separate window).
     */
    public static boolean handleTabDropInWindow(
            Context destContext,
            Tab tab,
            boolean isTabInGroup,
            TabModelSelector destTabModelSelector,
            int destWindowId,
            @DragDropType int dragDropType,
            IntSupplier sameModelDestIndexSupplier,
            @Nullable IntConsumer onSameModelDrop) {
        if (!moveToDestWindow(
                destContext,
                tab.isIncognitoBranded(),
                tab.isOffTheRecord(),
                destTabModelSelector,
                sameModelDestIndexSupplier,
                destIndex ->
                        MultiInstanceOrchestratorFactory.getInstance()
                                .moveTabsToWindowByIdChecked(
                                        destWindowId,
                                        Collections.singletonList(tab),
                                        destIndex,
                                        /* destGroupTabId= */ Tab.INVALID_TAB_ID,
                                        /* bringToFront= */ true),
                onSameModelDrop)) {
            return false;
        }
        // Record user action when a grouped tab is re-parented out of its group.
        if (isTabInGroup) {
            RecordUserAction.record("MobileToolbarReorderTab.TabRemovedFromGroup");
        }
        DragDropMetricUtils.recordDragDropType(
                dragDropType, /* isTabGroup= */ false, /* isMultiTab= */ false);
        return true;
    }

    /**
     * Handles dropping multiple dragged {@link Tab}s into a destination window.
     *
     * @param destContext The destination activity context (used for toasts).
     * @param tabs The list of dragged {@link Tab}s.
     * @param destTabModelSelector The destination {@link TabModelSelector}.
     * @param destWindowId The destination window ID.
     * @param dragDropType The {@link DragDropType} to record on success.
     * @param sameModelDestIndexSupplier Computes the insertion index for same-model drops (not
     *     called for cross-model drops, which append to the end of the matching model).
     * @param onSameModelDrop Optional callback run with the destination index after a same-model
     *     reparent (never called for cross-model drops).
     * @return {@code true} if the drop was handled, {@code false} if rejected (for example,
     *     cross-model drop while incognito opens as a separate window).
     */
    public static boolean handleMultiTabDropInWindow(
            Context destContext,
            List<Tab> tabs,
            TabModelSelector destTabModelSelector,
            int destWindowId,
            @DragDropType int dragDropType,
            IntSupplier sameModelDestIndexSupplier,
            @Nullable IntConsumer onSameModelDrop) {
        if (tabs.isEmpty()) return false;
        Tab firstTab = tabs.get(0);
        if (!moveToDestWindow(
                destContext,
                firstTab.isIncognitoBranded(),
                firstTab.isOffTheRecord(),
                destTabModelSelector,
                sameModelDestIndexSupplier,
                destIndex ->
                        MultiInstanceOrchestratorFactory.getInstance()
                                .moveTabsToWindowByIdChecked(
                                        destWindowId,
                                        tabs,
                                        destIndex,
                                        /* destGroupTabId= */ Tab.INVALID_TAB_ID,
                                        /* bringToFront= */ true),
                onSameModelDrop)) {
            return false;
        }
        DragDropMetricUtils.recordDragDropType(
                dragDropType, /* isTabGroup= */ false, /* isMultiTab= */ true);
        return true;
    }

    /**
     * Handles dropping a dragged tab group into a destination window.
     *
     * @param destContext The destination activity context (used for toasts).
     * @param tabGroupMetadata Metadata describing the dragged tab group.
     * @param destTabModelSelector The destination {@link TabModelSelector}.
     * @param destWindowId The destination window ID.
     * @param dragDropType The {@link DragDropType} to record on success.
     * @param sameModelDestIndexSupplier Computes the insertion index for same-model drops (not
     *     called for cross-model drops, which append to the end of the matching model).
     * @return {@code true} if the drop was handled, {@code false} if rejected (for example, the
     *     group contains an MHTML tab, or a cross-model drop while incognito opens as a window).
     */
    public static boolean handleGroupDropInWindow(
            Context destContext,
            TabGroupMetadata tabGroupMetadata,
            TabModelSelector destTabModelSelector,
            int destWindowId,
            @DragDropType int dragDropType,
            IntSupplier sameModelDestIndexSupplier) {
        if (disallowDragWithMhtmlTab(destContext, tabGroupMetadata.mhtmlTabTitle)) {
            return false;
        }
        if (!moveToDestWindow(
                destContext,
                tabGroupMetadata.isIncognito,
                tabGroupMetadata.isIncognito,
                destTabModelSelector,
                sameModelDestIndexSupplier,
                destIndex ->
                        MultiInstanceOrchestratorFactory.getInstance()
                                .moveTabGroupToWindowByIdChecked(
                                        destWindowId,
                                        tabGroupMetadata,
                                        destIndex,
                                        /* bringToFront= */ true),
                /* onSameModelDrop= */ null)) {
            return false;
        }
        DragDropMetricUtils.recordDragDropType(
                dragDropType, /* isTabGroup= */ true, /* isMultiTab= */ false);
        return true;
    }

    /**
     * @param isDraggedIncognito Whether the dragged item is in incognito mode.
     * @param destTabModelSelector The destination {@link TabModelSelector} to act on.
     * @return Whether the dragged item belongs to same model as the destination window.
     */
    public static boolean doesBelongToCurrentModel(
            boolean isDraggedIncognito, @Nullable TabModelSelector destTabModelSelector) {
        if (destTabModelSelector == null) return false;
        TabModel currentModel = destTabModelSelector.getCurrentModel();
        if (currentModel == null) return false;
        return currentModel.isIncognitoBranded() == isDraggedIncognito;
    }

    /**
     * Retrieves {@link TabGroupMetadata} from the global drag-and-drop state.
     *
     * @param globalState The {@link DragDropGlobalState} containing drag data, or null.
     * @return The {@link TabGroupMetadata} if available, otherwise {@code null}.
     */
    public static @Nullable TabGroupMetadata getTabGroupMetadataFromGlobalState(
            @Nullable DragDropGlobalState globalState) {
        if (globalState != null
                && globalState.getData() instanceof ChromeTabGroupDropDataAndroid data) {
            return data.tabGroupMetadata;
        }
        return null;
    }

    /**
     * Retrieves a list of {@link Tab}s from the global drag-and-drop state.
     *
     * @param globalState The {@link DragDropGlobalState} containing drag data, or null.
     * @return The list of {@link Tab}s if available, otherwise {@code null}.
     */
    public static @Nullable List<Tab> getTabsFromGlobalState(
            @Nullable DragDropGlobalState globalState) {
        if (globalState != null
                && globalState.getData() instanceof ChromeMultiTabDropDataAndroid data) {
            return data.tabs;
        }
        return null;
    }

    /**
     * Retrieves the primary {@link Tab} from the global drag-and-drop state.
     *
     * @param globalState The {@link DragDropGlobalState} containing drag data, or null.
     * @return The primary {@link Tab} if available, otherwise {@code null}.
     */
    public static @Nullable Tab getPrimaryTabFromGlobalState(
            @Nullable DragDropGlobalState globalState) {
        if (globalState != null
                && globalState.getData() instanceof ChromeMultiTabDropDataAndroid data) {
            return data.primaryTab;
        }
        return null;
    }

    /**
     * Retrieves a {@link Tab} from the global drag-and-drop state.
     *
     * @param globalState The {@link DragDropGlobalState} containing drag data, or null.
     * @return The {@link Tab} if available, otherwise {@code null}.
     */
    public static @Nullable Tab getTabFromGlobalState(@Nullable DragDropGlobalState globalState) {
        if (globalState != null && globalState.getData() instanceof ChromeTabDropDataAndroid data) {
            return data.tab;
        }
        return null;
    }

    /**
     * Checks whether the dragged tab is part of a tab group.
     *
     * @param globalState The {@link DragDropGlobalState} containing drag data.
     * @return {@code true} if the dragged tab is part of a tab group, {@code false} otherwise.
     */
    public static boolean isTabInGroupFromGlobalState(DragDropGlobalState globalState) {
        if (globalState.getData() instanceof ChromeTabDropDataAndroid data) {
            return data.isTabInGroup;
        }
        return false;
    }

    // TODO(crbug.com/598182590): Collapse isDraggedIncognito into isDraggedOtr once
    // doesBelongToCurrentModel() and TabGroupMetadata.isIncognito key on isOffTheRecord().
    private static boolean moveToDestWindow(
            Context destContext,
            boolean isDraggedIncognito,
            boolean isDraggedOtr,
            TabModelSelector destTabModelSelector,
            IntSupplier sameModelDestIndexSupplier,
            IntConsumer moveAction,
            @Nullable IntConsumer onSameModelDrop) {
        boolean isSameModel = doesBelongToCurrentModel(isDraggedIncognito, destTabModelSelector);
        // Reject cross-model drops if incognito is opened as a new window.
        if (!isSameModel && IncognitoUtils.shouldOpenIncognitoAsWindow()) {
            return false;
        }
        int destIndex =
                isSameModel
                        ? sameModelDestIndexSupplier.getAsInt()
                        : destTabModelSelector.getModel(isDraggedOtr).getCount();
        moveAction.accept(destIndex);
        if (!isSameModel) {
            Toast.makeText(destContext, R.string.tab_dropped_different_model, Toast.LENGTH_LONG)
                    .show();
        } else if (onSameModelDrop != null) {
            onSameModelDrop.accept(destIndex);
        }
        return true;
    }

    /**
     * Checks if the dragged group contains an MHTML tab (identified via a non-null tab title) and
     * shows a toast message to inform the user that the tab cannot be moved.
     */
    private static boolean disallowDragWithMhtmlTab(
            Context destContext, @Nullable String tabTitle) {
        if (tabTitle == null) return false;
        String text = destContext.getString(R.string.tab_cannot_be_moved, tabTitle);
        Toast.makeText(destContext, text, Toast.LENGTH_LONG).show();
        DragDropMetricUtils.recordDragDropResult(
                DragDropResult.IGNORED_MHTML_TAB, /* isTabGroup= */ true, /* isMultiTab= */ false);
        return true;
    }
}
