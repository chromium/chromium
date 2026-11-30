// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.
package org.chromium.chrome.browser.compositor.overlays.strip.reorder;

import static org.mockito.Mockito.reset;
import static org.mockito.Mockito.spy;
import static org.mockito.Mockito.when;

import android.animation.Animator;
import android.animation.Animator.AnimatorListener;
import android.animation.AnimatorSet;
import android.app.Activity;
import android.graphics.PointF;
import android.view.View;

import org.junit.Rule;
import org.mockito.ArgumentCaptor;
import org.mockito.Captor;
import org.mockito.Mock;
import org.mockito.Spy;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.Robolectric;

import org.chromium.base.ContextUtils;
import org.chromium.base.Token;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.SettableNullableObservableSupplier;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.compositor.overlays.strip.AnimationHost;
import org.chromium.chrome.browser.compositor.overlays.strip.ScrollDelegate;
import org.chromium.chrome.browser.compositor.overlays.strip.StripLayoutGroupTitle;
import org.chromium.chrome.browser.compositor.overlays.strip.StripLayoutTab;
import org.chromium.chrome.browser.compositor.overlays.strip.StripLayoutUtils;
import org.chromium.chrome.browser.compositor.overlays.strip.StripLayoutView;
import org.chromium.chrome.browser.compositor.overlays.strip.reorder.ReorderDelegate.StripUpdateDelegate;
import org.chromium.chrome.browser.layouts.animation.CompositorAnimationHandler;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabSelectionType;
import org.chromium.chrome.browser.tab_ui.ActionConfirmationManager;
import org.chromium.chrome.browser.tabmodel.TabUngrouper;
import org.chromium.chrome.test.util.browser.tabmodel.MockTabModel;
import org.chromium.components.tab_groups.TabGroupId;
import org.chromium.components.tabs.TabAlert;

import java.util.ArrayList;
import java.util.List;
import java.util.function.Supplier;

public abstract class ReorderStrategyTestBase {
    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    // Constants
    protected static final float EPSILON = 0.001f;

    protected static final int TAB_WIDTH = 50;
    protected static final float EFFECTIVE_TAB_WIDTH =
            TAB_WIDTH - StripLayoutUtils.TAB_OVERLAP_WIDTH_DP;
    protected static final int EFFECTIVE_PINNED_TAB_WIDTH =
            (int) (StripLayoutUtils.PINNED_TAB_WIDTH_DP - StripLayoutUtils.TAB_OVERLAP_WIDTH_DP);
    protected static final PointF DRAG_START_POINT = new PointF(70f, 20f);

    protected static final Token GROUP_ID1 = new Token(/* high= */ 1L, /* low= */ 1L);
    protected static final Token GROUP_ID2 = new Token(/* high= */ 2L, /* low= */ 2L);
    protected static final Token GROUP_ID3 = new Token(/* high= */ 3L, /* low= */ 3L);

    protected static final int TAB_ID1 = 1;
    protected static final int TAB_ID2 = 2;
    protected static final int TAB_ID3 = 3;
    protected static final int TAB_ID4 = 4;
    protected static final int TAB_ID5 = 5;
    protected static final int TAB_ID6 = 6;
    protected static final int[] TAB_IDS = {TAB_ID1, TAB_ID2, TAB_ID3, TAB_ID4, TAB_ID5, TAB_ID6};

    // Dependencies
    private Activity mActivity;
    protected MockTabModel mModel;
    @Mock protected Profile mProfile;
    @Mock protected ActionConfirmationManager mActionConfirmationManager;
    @Mock protected StripUpdateDelegate mStripUpdateDelegate;
    @Mock protected ScrollDelegate mScrollDelegate;
    @Mock protected ReorderDelegate mReorderDelegate;
    @Mock protected Supplier<Float> mTabWidthSupplier;
    @Mock protected Supplier<Long> mLastReorderScrollTimeSupplier;
    @Mock protected TabUngrouper mTabUnGrouper;
    @Spy protected AnimationHost mAnimationHost = new TestAnimationHost();
    protected final View mContainerView = new View(ContextUtils.getApplicationContext());

    // Data
    protected SettableNullableObservableSupplier<Token> mGroupIdToHideSupplier =
            ObservableSuppliers.createNullable();
    protected StripLayoutTab[] mStripTabs = new StripLayoutTab[0];
    protected StripLayoutGroupTitle[] mGroupTitles = new StripLayoutGroupTitle[0];
    protected StripLayoutView[] mStripViews = new StripLayoutView[0];
    protected StripLayoutTab mPinnedTab1;
    protected StripLayoutTab mPinnedTab2;
    protected StripLayoutTab mUngroupedTab;
    protected StripLayoutGroupTitle mGroupTitle1;
    protected StripLayoutGroupTitle mGroupTitle2;
    protected StripLayoutView[] mExpandedGroup;
    protected StripLayoutView[] mCollapsedGroup;

    protected StripLayoutTab mInteractingTab;
    protected StripLayoutGroupTitle mInteractingGroupTitle;

    // Captors
    @Captor ArgumentCaptor<List<Tab>> mTabListCaptor;
    @Captor ArgumentCaptor<TabGroupId> mTabGroupIdCaptor;

    protected void setup() {
        mActivity = Robolectric.buildActivity(Activity.class).setup().get();
        // StripLayoutViews need styles during initializations.
        mActivity.setTheme(R.style.Theme_BrowserUI_DayNight);
        mModel = spy(new MockTabModel(mProfile, /* delegate= */ null));
        for (int id : TAB_IDS) mModel.addTab(id);
        mModel.setIndex(0, TabSelectionType.FROM_USER);

        when(mTabWidthSupplier.get()).thenReturn((float) TAB_WIDTH);
        when(mLastReorderScrollTimeSupplier.get()).thenReturn(0L);
        when(mModel.getTabUngrouper()).thenReturn(mTabUnGrouper);
        setupStripViews();
    }

    protected abstract void setupStripViews();

    protected StripLayoutGroupTitle buildGroupTitle(Token groupId, int x) {
        StripLayoutGroupTitle title =
                new StripLayoutGroupTitle(mActivity, null, null, null, null, null, false, groupId);
        setDrawProperties(title, x);
        return title;
    }

    protected StripLayoutTab buildStripTab(int id, int x) {
        StripLayoutTab tab =
                new StripLayoutTab(
                        mActivity,
                        id,
                        null,
                        null,
                        null,
                        null,
                        null,
                        null,
                        false,
                        false,
                        /* alertState= */ TabAlert.NONE);
        setDrawProperties(tab, x);
        return tab;
    }

    protected StripLayoutTab buildPinnedStripTab(int id, int x) {
        StripLayoutTab tab = buildStripTab(id, x);
        tab.setIsPinned(true);
        tab.setWidth(StripLayoutUtils.PINNED_TAB_WIDTH_DP);
        Tab modelTab = mModel.getTabById(id);
        if (modelTab != null) {
            modelTab.setIsPinned(true);
        }
        return tab;
    }

    /**
     * Sets up a strip layout with pinned tabs at the front:
     * [Pinned1][Pinned2][Unpinned][ExpandedGroup][CollapsedGroup][LastTab]
     */
    protected void setupStripViewsWithPinnedTabs() {
        // Reset mModel and clear group state on the 6 existing tabs.
        reset(mModel);
        when(mModel.getTabUngrouper()).thenReturn(mTabUnGrouper);
        for (int id : TAB_IDS) {
            mModel.getTabById(id).setTabGroupId(null);
        }
        mModel.setIndex(0, TabSelectionType.FROM_USER);

        int pinnedEffectiveWidth = EFFECTIVE_PINNED_TAB_WIDTH;
        mPinnedTab1 = buildPinnedStripTab(TAB_ID1, /* x= */ 0);
        mPinnedTab2 = buildPinnedStripTab(TAB_ID2, pinnedEffectiveWidth);

        int startX = 2 * pinnedEffectiveWidth;
        List<StripLayoutView> viewsList = new ArrayList<>();
        List<StripLayoutTab> tabsList = new ArrayList<>();
        List<StripLayoutGroupTitle> titlesList = new ArrayList<>();

        viewsList.add(mPinnedTab1);
        viewsList.add(mPinnedTab2);
        tabsList.add(mPinnedTab1);
        tabsList.add(mPinnedTab2);

        mUngroupedTab = buildStripTab(TAB_ID3, startX);
        viewsList.add(mUngroupedTab);
        tabsList.add(mUngroupedTab);
        startX += TAB_WIDTH;

        mGroupTitle1 = buildGroupTitle(GROUP_ID1, startX);
        StripLayoutTab groupTab1 = buildStripTab(TAB_ID4, startX + TAB_WIDTH);
        mockTabGroup(GROUP_ID1, mModel.getTabById(TAB_ID4));
        mGroupTitle1.setBottomIndicatorWidth(2 * TAB_WIDTH);
        mExpandedGroup = new StripLayoutView[] {mGroupTitle1, groupTab1};
        viewsList.add(mGroupTitle1);
        viewsList.add(groupTab1);
        titlesList.add(mGroupTitle1);
        tabsList.add(groupTab1);

        mGroupTitle2 = buildGroupTitle(GROUP_ID2, startX + 2 * TAB_WIDTH);
        StripLayoutTab groupTab2 = buildStripTab(TAB_ID5, startX + 3 * TAB_WIDTH);
        mockTabGroup(GROUP_ID2, mModel.getTabById(TAB_ID5));
        mGroupTitle2.setCollapsed(true);
        groupTab2.setCollapsed(true);
        mCollapsedGroup = new StripLayoutView[] {mGroupTitle2, groupTab2};
        viewsList.add(mGroupTitle2);
        viewsList.add(groupTab2);
        titlesList.add(mGroupTitle2);
        tabsList.add(groupTab2);

        StripLayoutTab lastTab = buildStripTab(TAB_ID6, startX + 4 * TAB_WIDTH);
        viewsList.add(lastTab);
        tabsList.add(lastTab);

        mStripViews = viewsList.toArray(new StripLayoutView[0]);
        mStripTabs = tabsList.toArray(new StripLayoutTab[0]);
        mGroupTitles = titlesList.toArray(new StripLayoutGroupTitle[0]);
    }

    private void setDrawProperties(StripLayoutView view, int x) {
        view.setIdealX(x);
        view.setDrawX(x);
        view.setDrawY(0);
        view.setHeight(40);
        view.setWidth(TAB_WIDTH);
        // Reset touch target inset to only use draw properties for position calculations.
        view.setTouchTargetInsets(0f, 0f, 0f, 0f);
        view.setVisible(true);
    }

    protected void mockTabGroup(Token groupId, Tab... tabs) {
        List<Tab> tabList = List.of(tabs);
        for (Tab tab : tabList) {
            when(mModel.isTabInTabGroup(tab)).thenReturn(true);
            tab.setTabGroupId(TabGroupId.fromOptionalToken(groupId));
        }
        when(mModel.getTabsInGroup(TabGroupId.fromOptionalToken(groupId))).thenReturn(tabList);
        when(mModel.getTabCountForGroup(TabGroupId.fromOptionalToken(groupId)))
                .thenReturn(tabList.size());
    }

    private static class TestAnimationHost implements AnimationHost {

        private final CompositorAnimationHandler mHandler =
                new CompositorAnimationHandler(() -> {});
        private AnimatorSet mRunningAnimations = new AnimatorSet();

        TestAnimationHost() {
            CompositorAnimationHandler.setTestingMode(true);
        }

        @Override
        public CompositorAnimationHandler getAnimationHandler() {
            return mHandler;
        }

        @Override
        public void finishAnimations() {
            mRunningAnimations.end();
        }

        @Override
        public void finishAnimationsAndPushTabUpdates() {
            finishAnimations();
        }

        @Override
        public void startAnimations(List<Animator> animationList, AnimatorListener listener) {
            finishAnimations();
            // Use a new set each time, since restarting a set with new children fails on SDK 29
            // when targetSdk >= O.
            mRunningAnimations = new AnimatorSet();
            mRunningAnimations.playTogether(animationList);
            if (listener != null) mRunningAnimations.addListener(listener);
            mRunningAnimations.start();
            // Immediately end to be able to verify end state.
            finishAnimations();
        }

        @Override
        public void queueAnimations(List<Animator> animationList, AnimatorListener listener) {
            startAnimations(animationList, listener);
        }
    }
}
