// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.dragdrop;

import android.content.ClipDescription;
import android.content.Context;
import android.view.DragEvent;
import android.view.View;
import android.view.View.OnDragListener;

import org.chromium.build.annotations.Contract;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.layouts.LayoutStateProvider;
import org.chromium.chrome.browser.layouts.LayoutType;
import org.chromium.chrome.browser.multiwindow.MultiInstanceManager;
import org.chromium.chrome.browser.ntp.NewTabPage;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tabmodel.TabGroupMetadata;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;
import org.chromium.chrome.browser.ui.native_page.NativePage;
import org.chromium.ui.base.MimeTypeUtils;
import org.chromium.ui.dragdrop.DragDropGlobalState;
import org.chromium.ui.dragdrop.DragDropMetricUtils;
import org.chromium.ui.dragdrop.DragDropMetricUtils.DragDropResult;
import org.chromium.ui.dragdrop.DragDropMetricUtils.DragDropType;

import java.util.List;
import java.util.function.Supplier;

/**
 * Define the default behavior when {@link ChromeTabbedActivity} receive drag events that's not
 * consumed by any children views.
 */
@NullMarked
public class ChromeTabbedOnDragListener implements OnDragListener {

    private final MultiInstanceManager mMultiInstanceManager;
    private final TabModelSelector mTabModelSelector;
    private final Context mContext;
    private final Supplier<@Nullable LayoutStateProvider> mLayoutStateProviderSupplier;
    private @Nullable Tab mTabToEnableFakeBox;

    /**
     * Drag and Drop listener defines the default behavior {@link ChromeTabbedActivity} receive drag
     * events that's not consumed by any children views.
     *
     * @param multiInstanceManager The current {@link MultiInstanceManager}.
     * @param tabModelSelector Contains tab model info {@link TabModelSelector}.
     * @param context The current activity context.
     */
    public ChromeTabbedOnDragListener(
            MultiInstanceManager multiInstanceManager,
            TabModelSelector tabModelSelector,
            Context context,
            Supplier<@Nullable LayoutStateProvider> layoutStateProviderSupplier) {
        mMultiInstanceManager = multiInstanceManager;
        mTabModelSelector = tabModelSelector;
        mContext = context;
        mLayoutStateProviderSupplier = layoutStateProviderSupplier;
    }

    @Override
    public boolean onDrag(View view, DragEvent dragEvent) {
        ClipDescription clipDescription = dragEvent.getClipDescription();
        switch (dragEvent.getAction()) {
            case DragEvent.ACTION_DRAG_STARTED:
                // Only proceed if browser content is being dragged; otherwise, skip the operations.
                if (!MimeTypeUtils.clipDescriptionHasBrowserContent(clipDescription)
                        || !DragDropGlobalState.hasValue()) {
                    return false;
                }
                Tab selectedTab = mTabModelSelector.getCurrentTab();
                if (selectedTab != null && selectedTab.getNativePage() instanceof NewTabPage) {
                    mTabToEnableFakeBox = selectedTab;
                }
                return true;
            case DragEvent.ACTION_DROP:
                if (clipDescription == null) return false;
                // This is to prevent tab switcher from receiving drops. We might support dropping
                // into tab switcher in the future, but this should still be retained to prevent
                // dropping happens on top of tab switcher toolbar.
                boolean isTabGroupDrop =
                        clipDescription.hasMimeType(MimeTypeUtils.CHROME_MIMETYPE_TAB_GROUP);
                boolean isMultiTabDrop =
                        clipDescription.hasMimeType(MimeTypeUtils.CHROME_MIMETYPE_MULTI_TAB);
                if (mLayoutStateProviderSupplier.get() == null
                        || mLayoutStateProviderSupplier.get().isLayoutVisible(LayoutType.HUB)) {
                    DragDropMetricUtils.recordDragDropResult(
                            DragDropResult.IGNORED_TAB_SWITCHER, isTabGroupDrop, isMultiTabDrop);
                    return false;
                }
                boolean res;
                if (isTabGroupDrop) {
                    res = handleGroupDrop(dragEvent);
                } else if (isMultiTabDrop) {
                    res = handleMultiTabDrop(dragEvent);
                } else {
                    assert clipDescription.hasMimeType(MimeTypeUtils.CHROME_MIMETYPE_TAB);
                    res = handleTabDrop(dragEvent);
                }
                if (res) DragDropGlobalState.notifyChromeHandledDrop(dragEvent);
                return res;
            case DragEvent.ACTION_DRAG_ENDED:
                // Re-enable the NTP we disabled at DRAG_STARTED if any.
                if (mTabToEnableFakeBox != null) {
                    NativePage nativePage = mTabToEnableFakeBox.getNativePage();
                    if (nativePage instanceof NewTabPage ntp) {
                        ntp.enableSearchBoxEditText(true);
                    }
                    // Don't keep a reference to the tab (which may be closed) after the drag.
                    mTabToEnableFakeBox = null;
                }

                // If the selected tab changed to a different NTP during the drag, re-enable that
                // too.
                final Tab curSelectedTab = mTabModelSelector.getCurrentTab();
                final NewTabPage currentNtp =
                        (curSelectedTab != null
                                        && curSelectedTab.getNativePage() instanceof NewTabPage ntp)
                                ? ntp
                                : null;

                if (currentNtp != null) {
                    currentNtp.enableSearchBoxEditText(true);
                }
        }
        return false;
    }

    private boolean handleTabDrop(DragEvent dragEvent) {
        DragDropGlobalState globalState = DragDropGlobalState.getState(dragEvent);
        Tab draggedTab = ChromeDragDropUtils.getTabFromGlobalState(globalState);
        if (!validDragEvent(
                globalState, draggedTab, /* isTabGroup= */ false, /* isMultiTab= */ false)) {
            return false;
        }
        return ChromeDragDropUtils.handleTabDropInWindow(
                mContext,
                draggedTab,
                ChromeDragDropUtils.isTabInGroupFromGlobalState(globalState),
                mTabModelSelector,
                mMultiInstanceManager.getCurrentInstanceId(),
                DragDropType.TAB_STRIP_TO_CONTENT,
                this::getSameModelDestIndex,
                /* onSameModelDrop= */ null);
    }

    private boolean handleMultiTabDrop(DragEvent dragEvent) {
        DragDropGlobalState globalState = DragDropGlobalState.getState(dragEvent);
        List<Tab> draggedTabs = ChromeDragDropUtils.getTabsFromGlobalState(globalState);
        if (!validDragEvent(
                globalState, draggedTabs, /* isTabGroup= */ false, /* isMultiTab= */ true)) {
            return false;
        }
        return ChromeDragDropUtils.handleMultiTabDropInWindow(
                mContext,
                draggedTabs,
                mTabModelSelector,
                mMultiInstanceManager.getCurrentInstanceId(),
                DragDropType.TAB_STRIP_TO_CONTENT,
                this::getSameModelDestIndex,
                /* onSameModelDrop= */ null);
    }

    private boolean handleGroupDrop(DragEvent dragEvent) {
        DragDropGlobalState globalState = DragDropGlobalState.getState(dragEvent);
        TabGroupMetadata tabGroupMetadata =
                ChromeDragDropUtils.getTabGroupMetadataFromGlobalState(globalState);
        if (!validDragEvent(
                globalState, tabGroupMetadata, /* isTabGroup= */ true, /* isMultiTab= */ false)) {
            return false;
        }
        return ChromeDragDropUtils.handleGroupDropInWindow(
                mContext,
                tabGroupMetadata,
                mTabModelSelector,
                mMultiInstanceManager.getCurrentInstanceId(),
                DragDropType.TAB_STRIP_TO_CONTENT,
                this::getSameModelDestIndex);
    }

    private int getSameModelDestIndex() {
        Tab destTab = mTabModelSelector.getCurrentTab();
        if (destTab == null) return 0;
        return mTabModelSelector.getModel(destTab.isOffTheRecord()).indexOf(destTab) + 1;
    }

    @Contract("null, _, _, _ -> false; _, null, _, _ -> false")
    private boolean validDragEvent(
            @Nullable DragDropGlobalState globalState,
            @Nullable Object draggedData,
            boolean isTabGroup,
            boolean isMultiTab) {
        // The global state may already have been cleared by the time a drop arrives, e.g. if the
        // source window tore down its drag handler mid-drag. Reject the drop rather than crash.
        if (globalState == null || draggedData == null) {
            DragDropMetricUtils.recordDragDropResult(
                    DragDropResult.ERROR_CONTENT_NOT_FOUND,
                    /* isTabGroup= */ isTabGroup,
                    /* isMultiTab= */ isMultiTab);
            return false;
        }
        if (globalState.isDragSourceInstance(mMultiInstanceManager.getCurrentInstanceId())) {
            DragDropMetricUtils.recordDragDropResult(
                    DragDropResult.IGNORED_SAME_INSTANCE,
                    /* isTabGroup= */ isTabGroup,
                    /* isMultiTab= */ isMultiTab);
            return false;
        }
        return true;
    }
}
