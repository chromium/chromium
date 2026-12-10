// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.compositor.overlays.strip;

import static org.chromium.build.NullUtil.assumeNonNull;

import android.content.Context;
import android.graphics.Rect;
import android.graphics.drawable.Drawable;
import android.util.DisplayMetrics;
import android.view.HapticFeedbackConstants;
import android.view.View;

import androidx.annotation.DimenRes;
import androidx.annotation.VisibleForTesting;

import org.chromium.base.MathUtils;
import org.chromium.base.Token;
import org.chromium.base.metrics.RecordHistogram;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tabmodel.SplitTabData;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.tasks.tab_management.HoverCardView;
import org.chromium.chrome.browser.tasks.tab_management.TabOverflowMenuCoordinator;
import org.chromium.chrome.browser.tasks.tab_management.TabUiThemeUtil;
import org.chromium.components.split_tabs.SplitTabId;
import org.chromium.components.tab_group_sync.LocalTabGroupId;
import org.chromium.components.tab_group_sync.SavedTabGroup;
import org.chromium.components.tab_group_sync.TabGroupSyncService;
import org.chromium.components.tab_groups.TabGroupId;
import org.chromium.ui.base.LocalizationUtils;
import org.chromium.ui.util.StyleUtils;
import org.chromium.ui.widget.RectProvider;

import java.util.ArrayList;
import java.util.List;
import java.util.Objects;
import java.util.function.Supplier;

@NullMarked
public class StripLayoutUtils {
    // Position Constants.
    // The bottom indicator should align with the contents of the last tab in group. This value is
    // calculated as:
    // closeButtonEndPadding(10) + tabContainerEndPadding(16) + groupTitleStartMargin(13)
    //         - overlap(28-16) =
    public static final float TAB_GROUP_BOTTOM_INDICATOR_WIDTH_OFFSET = 27f;

    // Tab width constants.
    public static final float MIN_TAB_WIDTH_DESKTOP_DP = 68f;
    private static final float MIN_TAB_WIDTH_TABLET_DP = 108f;
    public static final float MAX_TAB_WIDTH_DP = TabUiThemeUtil.getMaxTabStripTabWidthDp();
    public static final float TAB_OVERLAP_WIDTH_DP = 28f;

    // Pinned tab width.
    public static final float PINNED_TAB_WIDTH_DP = MIN_TAB_WIDTH_DESKTOP_DP;

    // Animation Constants.
    public static final int ANIM_TAB_MOVE_MS = 125;
    public static final int ANIM_TAB_SLIDE_OUT_MS = 250;

    // Reorder Constants.
    public static final long INVALID_TIME = 0L;
    public static final float REORDER_OVERLAP_SWITCH_PERCENTAGE = 0.53f;

    // ============================================================================================
    // Tab group helpers
    // ============================================================================================

    /**
     * @param tabModel The {@link TabModel} that holds the given tabs.
     * @param tab1 A {@link Tab} that we're comparing.
     * @param tab2 A {@link Tab} that we're comparing.
     * @return Whether the two tabs are not related, and at least one is grouped.
     */
    public static boolean notRelatedAndEitherTabInGroup(TabModel tabModel, Tab tab1, Tab tab2) {
        return !Objects.equals(tab1.getTabGroupId(), tab2.getTabGroupId())
                && (tabModel.isTabInTabGroup(tab1) || tabModel.isTabInTabGroup(tab2));
    }

    /**
     * @param tabModel The {@link TabModel} that holds the given group.
     * @param tabId The ID of the given tab.
     * @return {@code true} if the tab is grouped and is the last tab in the group. False otherwise.
     */
    public static boolean isLastTabInGroup(TabModel tabModel, int tabId) {
        Tab tab = tabModel.getTabById(tabId);
        if (tab == null) {
            return false;
        }
        return tabModel.isTabInTabGroup(tab)
                && tabModel.getTabCountForGroup(tab.getTabGroupId()) == 1;
    }

    /**
     * @param tabModel The {@link TabModel} that holds the given group.
     * @param stripLayoutGroupTitle The {@link StripLayoutGroupTitle}
     * @return The number of tabs in the group associated with the group title.
     */
    public static int getNumOfTabsInGroup(
            @Nullable TabModel tabModel, StripLayoutGroupTitle stripLayoutGroupTitle) {
        return tabModel == null
                ? 0
                : tabModel.getTabCountForGroup(
                        TabGroupId.fromOptionalToken(stripLayoutGroupTitle.getTabGroupId()));
    }

    /**
     * @param tabModel The {@link TabModel} that holds the given group and tab.
     * @param stripTab The {@link StripLayoutTab}
     * @return Whether the given tab is at a non-last position in any group.
     */
    public static boolean isNonTrailingTabInGroup(TabModel tabModel, StripLayoutTab stripTab) {
        Tab tab = assumeNonNull(tabModel.getTabById(stripTab.getTabId()));
        if (tabModel.isTabInTabGroup(tab)) {
            List<Tab> relatedTabs = tabModel.getTabsInGroup(tab.getTabGroupId());
            Tab lastTab = relatedTabs.get(relatedTabs.size() - 1);
            return tab.getId() != lastTab.getId();
        }
        return false;
    }

    /**
     * @param stripTabs The list of {@link StripLayoutTab}.
     * @param view The {@link StripLayoutView} to check whether is the last pinned tab.
     * @return Whether the view is the last pinned tab.
     */
    public static boolean isLastPinnedTab(StripLayoutTab[] stripTabs, StripLayoutView view) {
        if (!(view instanceof StripLayoutTab tab)) return false;
        for (int i = 0; i < stripTabs.length; i++) {
            if (!stripTabs[i].getIsPinned()) {
                if (i > 0) {
                    return tab == stripTabs[i - 1];
                } else {
                    break;
                }
            }
        }
        return false;
    }

    /**
     * @param groupTitles A list of {@link StripLayoutGroupTitle}.
     * @param tabGroupId The tab group ID for the tab group title we're searching for.
     * @return The {@link StripLayoutGroupTitle} with the given root ID. {@code null} otherwise.
     */
    public static @Nullable StripLayoutGroupTitle findGroupTitle(
            StripLayoutGroupTitle[] groupTitles, @Nullable Token tabGroupId) {
        if (tabGroupId == null) return null;
        for (int i = 0; i < groupTitles.length; i++) {
            final StripLayoutGroupTitle groupTitle = groupTitles[i];
            if (tabGroupId.equals(groupTitle.getTabGroupId())) return groupTitle;
        }
        return null;
    }

    /**
     * @param groupTitles A list of {@link StripLayoutGroupTitle}.
     * @param collaborationId The sharing ID associated with the group.
     * @param tabGroupSyncService The sync service to get tab group data form.
     * @return The {@link StripLayoutGroupTitle} with the given tab group ID. {@code null}
     *     otherwise.
     */
    static @Nullable StripLayoutGroupTitle findGroupTitleByCollaborationId(
            StripLayoutGroupTitle[] groupTitles,
            String collaborationId,
            TabGroupSyncService tabGroupSyncService) {
        for (StripLayoutGroupTitle groupTitle : groupTitles) {
            SavedTabGroup savedTabGroup =
                    tabGroupSyncService.getGroup(
                            new LocalTabGroupId(
                                    TabGroupId.fromRawToken(groupTitle.getTabGroupId())));
            if (savedTabGroup != null
                    && savedTabGroup.collaborationId != null
                    && savedTabGroup.collaborationId.equals(collaborationId)) {
                return groupTitle;
            }
        }
        return null;
    }

    /**
     * @param groupTitle The tab group title indicator {@link StripLayoutGroupTitle}.
     * @param numTabsInGroup Number of tabs in the tab group.
     * @param effectiveTabWidth The width of a tab, accounting for overlap.
     * @return The total width of the group title and the number of tabs associated with it.
     */
    public static float calculateBottomIndicatorWidth(
            StripLayoutGroupTitle groupTitle, int numTabsInGroup, float effectiveTabWidth) {
        if (groupTitle == null || groupTitle.isCollapsed() || numTabsInGroup == 0) {
            return 0.f;
        }
        float totalTabWidth =
                effectiveTabWidth * numTabsInGroup - TAB_GROUP_BOTTOM_INDICATOR_WIDTH_OFFSET;
        return groupTitle.getWidth() + totalTabWidth;
    }

    /**
     * Calculates the bottom indicator width for a tab group from live {@link StripLayoutTab}s,
     * accounting for any Split Views inside the group.
     */
    public static float calculateBottomIndicatorWidth(
            @Nullable StripLayoutGroupTitle groupTitle,
            TabModel tabModel,
            StripLayoutTab[] stripTabs,
            float unpinnedTabWidth) {
        if (groupTitle == null || groupTitle.isCollapsed()) {
            return 0.f;
        }
        Token tabGroupId = groupTitle.getTabGroupId();
        float effectiveTabWidth = unpinnedTabWidth - TAB_OVERLAP_WIDTH_DP;
        float effectiveSplitHalfWidth =
                getSplitHalfTabWidth(unpinnedTabWidth) - TAB_OVERLAP_WIDTH_DP;
        float totalEffectiveWidth = 0.f;
        int liveTabCount = 0;
        for (StripLayoutTab stripTab : stripTabs) {
            if (stripTab.isDying()) continue;
            Tab tab = tabModel.getTabById(stripTab.getTabId());
            if (tab != null && tabGroupId.equals(TabGroupId.toOptionalToken(tab.getTabGroupId()))) {
                liveTabCount++;
                totalEffectiveWidth +=
                        tab.getSplitTabId() != null ? effectiveSplitHalfWidth : effectiveTabWidth;
            }
        }
        if (liveTabCount == 0) return 0.f;
        return groupTitle.getWidth()
                + totalEffectiveWidth
                - TAB_GROUP_BOTTOM_INDICATOR_WIDTH_OFFSET;
    }

    /** Returns a list of the {@link StripLayoutTab}s in a given group. */
    public static List<StripLayoutTab> getGroupedTabs(
            TabModel tabModel, StripLayoutTab[] stripTabs, Token tabGroupId) {
        ArrayList<StripLayoutTab> groupedTabs = new ArrayList<>();
        for (int i = 0; i < stripTabs.length; ++i) {
            final StripLayoutTab stripTab = stripTabs[i];
            final Tab tab = tabModel.getTabById(stripTab.getTabId());
            if (tab != null && tabGroupId.equals(TabGroupId.toOptionalToken(tab.getTabGroupId())))
                groupedTabs.add(stripTab);
        }
        return groupedTabs;
    }

    // ============================================================================================
    // Split View helpers
    // ============================================================================================

    /** Returns whether {@code tab1} and {@code tab2} belong to the same Split View. */
    public static boolean areTabsInSameSplit(StripLayoutTab tab1, StripLayoutTab tab2) {
        SplitTabId splitId = tab1.getSplitTabId();
        return splitId != null && splitId.equals(tab2.getSplitTabId());
    }

    /** Returns the {@link SplitTabData} for {@code tab}, or {@code null} if not in a Split View. */
    public static @Nullable SplitTabData getSplitTabData(TabModel tabModel, Tab tab) {
        SplitTabId splitId = tab.getSplitTabId();
        return splitId != null ? tabModel.getSplitTabData(splitId) : null;
    }

    /**
     * Returns the index of {@code tab} within its Split View (0 for start/leading pane, 1 for
     * end/trailing pane), or {@code -1} if {@code tab} is not part of a Split View.
     */
    public static int getIndexOfTabInSplit(TabModel tabModel, Tab tab) {
        SplitTabData splitData = getSplitTabData(tabModel, tab);
        return splitData != null ? splitData.tabs.indexOf(tab) : -1;
    }

    /**
     * Returns the Split View partner {@link StripLayoutTab} of {@code tab} from {@code stripTabs},
     * or {@code null} if not split or partner not found.
     */
    public static @Nullable StripLayoutTab findSplitPartner(
            StripLayoutTab[] stripTabs, StripLayoutTab tab) {
        SplitTabId splitId = tab.getSplitTabId();
        if (splitId == null) return null;
        for (StripLayoutTab candidate : stripTabs) {
            if (candidate != tab && splitId.equals(candidate.getSplitTabId())) {
                return candidate;
            }
        }
        return null;
    }

    /**
     * Returns the width of each half of an unpinned Split View so the combined outer width matches
     * {@code unpinnedTabWidthDp} at normal widths while enforcing {@code 2x} minimum width when
     * compressed.
     */
    public static float getSplitHalfTabWidth(float unpinnedTabWidthDp) {
        return Math.max(getMinTabWidthDp(), (unpinnedTabWidthDp + TAB_OVERLAP_WIDTH_DP) / 2.f);
    }

    /**
     * Returns the target width for {@code tab} given the strip's {@code cachedTabWidth} for
     * unpinned tabs, accounting for pinned and Split View tabs.
     */
    public static float getTabWidth(StripLayoutTab tab, float cachedTabWidth) {
        if (tab.getIsPinned()) return PINNED_TAB_WIDTH_DP;
        if (tab.isSplit()) return getSplitHalfTabWidth(cachedTabWidth);
        return cachedTabWidth;
    }

    // ============================================================================================
    // Tab util methods
    // ============================================================================================

    /** Returns the minimum tab width based on device density. */
    public static float getMinTabWidthDp() {
        return StyleUtils.shouldApplyDesktopDensity()
                ? MIN_TAB_WIDTH_DESKTOP_DP
                : MIN_TAB_WIDTH_TABLET_DP;
    }

    /** Returns the touch target size for tab strip buttons based on device density. */
    public static float getButtonTouchTargetSizeDp(Context context) {
        return StyleUtils.shouldApplyDesktopDensity()
                ? getDimensionDp(context, R.dimen.tab_strip_button_bg_size)
                : getDimensionDp(context, R.dimen.min_touch_target_size);
    }

    /**
     * Converts a dimension resource to DP.
     *
     * @param context The {@link Context} to retrieve resources.
     * @param id The dimension resource ID.
     * @return The dimension in DP.
     */
    public static float getDimensionDp(Context context, @DimenRes int id) {
        return Math.round(
                context.getResources().getDimension(id)
                        / context.getResources().getDisplayMetrics().density);
    }

    /**
     * @param tabWidthSupplier supplies the cached tab width for non-pinned tabs
     * @param isPinned Whether the tab is pinned; currently always false for grouped tabs.
     * @return Returns half of {@code mEffectiveTabWidth}.
     */
    public static float getHalfTabWidth(Supplier<Float> tabWidthSupplier, boolean isPinned) {
        return getEffectiveTabWidth(tabWidthSupplier, isPinned) / 2;
    }

    /**
     * @param tabWidthSupplier supplies the cached tab width for non-pinned tabs.
     * @param isPinned Whether the tab is pinned; currently always false for grouped tabs.
     * @return Returns the current effective tab width (accounting for overlap).
     */
    public static float getEffectiveTabWidth(Supplier<Float> tabWidthSupplier, boolean isPinned) {
        float tabWidth = isPinned ? PINNED_TAB_WIDTH_DP : tabWidthSupplier.get();
        return (tabWidth - TAB_OVERLAP_WIDTH_DP);
    }

    /**
     * @param x raw drag X in strip coordinates.
     * @param tabWidthSupplier supplies the cached tab width for non-pinned tabs.
     * @param isPinned Whether the tab is pinned; currently always false for grouped tabs.
     * @return Returns x shifted by half tab width to accommodate for tab drop.
     */
    public static float adjustXForTabDrop(
            float x, Supplier<Float> tabWidthSupplier, boolean isPinned) {
        return x
                - MathUtils.flipSignIf(
                        StripLayoutUtils.getHalfTabWidth(tabWidthSupplier, isPinned),
                        LocalizationUtils.isLayoutRtl());
    }

    // ============================================================================================
    // StripLayoutView/Tab array util methods
    // ============================================================================================

    /**
     * @param stripTabs The list of {@link StripLayoutTab}.
     * @param id The ID of the {@link StripLayoutTab} we're searching for.
     * @return The {@link StripLayoutTab}'s index. {@link TabModel#INVALID_TAB_INDEX} if not found.
     */
    public static int findIndexForTab(StripLayoutTab[] stripTabs, int id) {
        if (stripTabs == null || id == Tab.INVALID_TAB_ID) return TabModel.INVALID_TAB_INDEX;
        for (int i = 0; i < stripTabs.length; i++) {
            final StripLayoutTab stripTab = stripTabs[i];
            if (stripTab.getTabId() == id) return i;
        }
        return TabModel.INVALID_TAB_INDEX;
    }

    /**
     * @param stripTabs The list of {@link StripLayoutTab}.
     * @param id The ID of the {@link StripLayoutTab} we're searching for.
     * @return The {@link StripLayoutTab}. {@code null} if not found.
     */
    public static @Nullable StripLayoutTab findTabById(StripLayoutTab[] stripTabs, int id) {
        if (stripTabs == null) return null;
        for (int i = 0; i < stripTabs.length; i++) {
            if (stripTabs[i].getTabId() == id) return stripTabs[i];
        }
        return null;
    }

    /**
     * Returns a visible {@link StripLayoutView} at the given x-position, or {@code null} if none.
     *
     * @param views The list of {@link StripLayoutView}.
     * @param x The x position to use to retrieve view.
     * @param includeGroupTitles Whether to include group title when finding view.
     * @return View at x position. {@code null} if no view at position or if input criteria not met.
     */
    public static @Nullable StripLayoutView findViewAtPositionX(
            StripLayoutView[] views, float x, boolean includeGroupTitles) {
        for (StripLayoutView view : views) {
            float leftEdge;
            float rightEdge;
            if (view instanceof StripLayoutTab tab) {
                leftEdge = tab.getTouchTargetLeft();
                rightEdge = tab.getTouchTargetRight();
            } else {
                if (!includeGroupTitles) continue;
                leftEdge = view.getDrawX();
                rightEdge = leftEdge + view.getWidth();
            }
            if (LocalizationUtils.isLayoutRtl()) {
                leftEdge -= view.getTrailingMargin();
            } else {
                rightEdge += view.getTrailingMargin();
            }

            if (view.isVisible() && leftEdge <= x && x <= rightEdge) {
                return view;
            }
        }

        return null;
    }

    /**
     * @param views The list of {@link StripLayoutView}.
     * @return An array of the views that have not been dragged off the strip.
     */
    public static StripLayoutView[] getViewsOnStrip(StripLayoutView[] views) {
        int numViewsOnStrip = views.length;
        for (int i = 0; i < views.length; ++i) {
            if (views[i].isDraggedOffStrip()) --numViewsOnStrip;
        }

        int index = 0;
        StripLayoutView[] viewsOnStrip = new StripLayoutView[numViewsOnStrip];
        for (int i = 0; i < views.length; ++i) {
            final StripLayoutView view = views[i];
            if (!view.isDraggedOffStrip()) viewsOnStrip[index++] = view;
        }

        return viewsOnStrip;
    }

    // ============================================================================================
    // Array helpers
    // ============================================================================================

    /**
     * Moves an element in the given array.
     *
     * @param array The given array.
     * @param oldIndex The original index of the item we're moving.
     * @param newIndex The desired index of the item we're moving.
     */
    static <T> void moveElement(T[] array, int oldIndex, int newIndex) {
        if (oldIndex <= newIndex) {
            moveElementUp(array, oldIndex, newIndex);
        } else {
            moveElementDown(array, oldIndex, newIndex);
        }
    }

    private static <T> void moveElementUp(T[] array, int oldIndex, int newIndex) {
        assert oldIndex <= newIndex;
        if (oldIndex == newIndex) return;

        T elem = array[oldIndex];
        for (int i = oldIndex; i < newIndex; i++) {
            array[i] = array[i + 1];
        }
        array[newIndex] = elem;
    }

    private static <T> void moveElementDown(T[] array, int oldIndex, int newIndex) {
        assert oldIndex >= newIndex;
        if (oldIndex == newIndex) return;

        T elem = array[oldIndex];
        for (int i = oldIndex - 1; i >= newIndex; i--) {
            array[i + 1] = array[i];
        }
        array[newIndex] = elem;
    }

    public static <T> boolean arrayContains(T[] array, T desiredElem) {
        for (int i = 0; i < array.length; i++) {
            final T elem = array[i];
            if (elem == desiredElem) return true;
        }
        return false;
    }

    /**
     * Records the number of tabs that are currently multi-selected.
     *
     * @param tabModel The {@link TabModel}.
     */
    public static void recordTabMultiSelectionTabCount(@Nullable TabModel tabModel) {
        if (tabModel == null) return;
        RecordHistogram.recordCount100Histogram(
                "Tabs.Selections.Count", tabModel.getMultiSelectedTabsCount());
    }

    // Other methods.

    /**
     * Adjusts the anchor rect mathematically to align an Android PopupWindow across differing
     * coordinate spaces correctly.
     *
     * @param context The context used to load resources.
     * @param toolbarContainerView The parent toolbar view to anchor against.
     * @param isIncognito Whether the current profile is Incognito.
     * @param topPaddingDp The top padding of the strip in DP.
     * @param anchorRectProvider The provider of the original unadjusted Rect.
     */
    public static void getAdjustedAnchorRect(
            Context context,
            View toolbarContainerView,
            boolean isIncognito,
            float topPaddingDp,
            RectProvider anchorRectProvider) {
        getAdjustedAnchorRect(
                context,
                toolbarContainerView,
                isIncognito,
                topPaddingDp,
                anchorRectProvider,
                /* includeTopPadding= */ true);
    }

    public static void getAdjustedAnchorRect(
            Context context,
            View toolbarContainerView,
            boolean isIncognito,
            float topPaddingDp,
            RectProvider anchorRectProvider,
            boolean includeTopPadding) {
        if (toolbarContainerView == null) return;
        int[] toolbarCoordinates = new int[2];
        Rect backgroundPadding = new Rect();
        toolbarContainerView.getLocationInWindow(toolbarCoordinates);
        Drawable background = TabOverflowMenuCoordinator.getMenuBackground(context, isIncognito);
        background.getPadding(backgroundPadding);

        int xOffset =
                MathUtils.flipSignIf(
                        toolbarCoordinates[0] - backgroundPadding.left,
                        LocalizationUtils.isLayoutRtl());
        int topPaddingPx =
                includeTopPadding
                        ? Math.round(
                                topPaddingDp * context.getResources().getDisplayMetrics().density)
                        : 0;
        anchorRectProvider.getRect().offset(xOffset, toolbarCoordinates[1] + topPaddingPx);
    }

    public static void performHapticFeedback(View view) {
        if (view == null) return;
        view.performHapticFeedback(HapticFeedbackConstants.LONG_PRESS);
    }

    /**
     * Get the x and y coordinates of the position of the hover card, in px.
     *
     * @param hoverCardView The {@link HoverCardView} being positioned.
     * @param isActiveTab Whether the tab is the active tab, {@code true} if the hovered tab is also
     *     the active tab, {@code false} otherwise.
     * @param tabX The tab x-position to compute hover card positioning.
     * @param tabWidth The tab width to compute hover card positioning.
     * @param height The height of the strip stack, to determine the y position of the card.
     * @param topPadding The top padding applied to the tab strip, in dp.
     * @return A float array specifying the x (array[0]) and y (array[1]) coordinates of the
     *     position of the hover card, in px.
     */
    @VisibleForTesting
    public static float[] getHoverCardPosition(
            HoverCardView hoverCardView,
            boolean isActiveTab,
            float tabX,
            float tabWidth,
            float height,
            float topPadding) {
        Context context = hoverCardView.getContext();
        // 1. Determine the window width.
        DisplayMetrics displayMetrics = context.getResources().getDisplayMetrics();
        float displayDensity = displayMetrics.density;
        float windowWidthPx = displayMetrics.widthPixels;
        float windowWidthDp = windowWidthPx / displayDensity;

        // 2. Determine the hover card width.
        int maxCardWidthPx = HoverCardView.getHoverCardWidthPx(context);
        hoverCardView.measure(
                View.MeasureSpec.makeMeasureSpec(maxCardWidthPx, View.MeasureSpec.EXACTLY),
                View.MeasureSpec.makeMeasureSpec(0, View.MeasureSpec.UNSPECIFIED));
        float hoverCardWidthPx =
                hoverCardView.getMeasuredWidth() > 0
                        ? hoverCardView.getMeasuredWidth()
                        : maxCardWidthPx;
        float hoverCardWidthDp = hoverCardWidthPx / displayDensity;

        // 3. Determine the horizontal position of the hover card.
        float hoverCardXDp =
                LocalizationUtils.isLayoutRtl() ? (tabX - (hoverCardWidthDp - tabWidth)) : tabX;
        // Adjust the inactive folio tab hover card to align with the tab container
        // edge.
        if (!isActiveTab) {
            hoverCardXDp +=
                    MathUtils.flipSignIf(
                            context.getResources()
                                            .getDimension(R.dimen.inactive_tab_hover_card_x_offset)
                                    / displayDensity,
                            LocalizationUtils.isLayoutRtl());
        }

        // Adjust the card to account for the shadow length of the background drawable.
        hoverCardXDp -=
                context.getResources().getDimension(R.dimen.popup_menu_shadow_length)
                        / displayDensity;

        float windowHorizontalMarginDp =
                context.getResources().getDimension(R.dimen.tab_hover_card_window_horizontal_margin)
                        / displayDensity;
        // Align the hover card at a minimum horizontal margin of 8dp from the window left edge.
        if (hoverCardXDp < windowHorizontalMarginDp) {
            hoverCardXDp = windowHorizontalMarginDp;
        }
        // Align the hover card at a minimum horizontal margin of 8dp from the window right edge.
        if (hoverCardXDp + hoverCardWidthDp > windowWidthDp - windowHorizontalMarginDp) {
            hoverCardXDp = windowWidthDp - hoverCardWidthDp - windowHorizontalMarginDp;
        }

        // 4. Determine the vertical position of the hover card.
        float hoverCardYDp = height + topPadding;

        // Adjust the card to account for the shadow length of the background drawable.
        hoverCardYDp -=
                context.getResources().getDimension(R.dimen.popup_menu_shadow_length)
                        / displayDensity;

        return new float[] {hoverCardXDp * displayDensity, hoverCardYDp * displayDensity};
    }
}
