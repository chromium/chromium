// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tasks.tab_management;

import static androidx.test.espresso.matcher.ViewMatchers.assertThat;

import static org.hamcrest.CoreMatchers.equalTo;
import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyBoolean;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.doAnswer;
import static org.mockito.Mockito.doReturn;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.spy;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import static org.chromium.chrome.browser.tasks.tab_management.MessageCardViewProperties.MESSAGE_TYPE;
import static org.chromium.chrome.browser.tasks.tab_management.TabListModel.CardProperties.CARD_ALPHA;
import static org.chromium.chrome.browser.tasks.tab_management.TabListModel.CardProperties.CARD_ANIMATION_STATUS;
import static org.chromium.chrome.browser.tasks.tab_management.TabListModel.CardProperties.CARD_TYPE;
import static org.chromium.chrome.browser.tasks.tab_management.TabListModel.CardProperties.ModelType.TAB;
import static org.chromium.chrome.browser.tasks.tab_management.TabProperties.IS_PINNED;

import android.app.Activity;
import android.content.Context;
import android.graphics.Canvas;
import android.graphics.Rect;
import android.util.SparseArray;
import android.view.InputDevice;
import android.view.MotionEvent;
import android.view.View;
import android.view.ViewGroup;

import androidx.recyclerview.widget.GridLayoutManager;
import androidx.recyclerview.widget.ItemTouchHelper;
import androidx.recyclerview.widget.RecyclerView;
import androidx.recyclerview.widget.RecyclerView.OnItemTouchListener;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.Spy;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.Robolectric;

import org.chromium.base.CallbackUtils;
import org.chromium.base.ContextUtils;
import org.chromium.base.Token;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.RobolectricUtil;
import org.chromium.base.test.util.UserActionTester;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.feature_engagement.TrackerFactory;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tabmodel.TabGroupMergeNotificationType;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.tabmodel.TabUngrouper;
import org.chromium.chrome.browser.tasks.tab_management.TabListMediator.TabListLayoutType;
import org.chromium.chrome.browser.tasks.tab_management.TabListModel.AnimationStatus;
import org.chromium.chrome.browser.tasks.tab_management.TabListModel.CardProperties;
import org.chromium.chrome.browser.tasks.tab_management.TabListModel.CardProperties.ModelType;
import org.chromium.chrome.browser.tasks.tab_management.TabProperties.UiType;
import org.chromium.chrome.browser.tasks.tab_management.TabSwitcherMessageManager.MessageType;
import org.chromium.components.feature_engagement.EventConstants;
import org.chromium.components.feature_engagement.Tracker;
import org.chromium.components.tab_groups.TabGroupId;
import org.chromium.ui.modelutil.MVCListAdapter.ListItem;
import org.chromium.ui.modelutil.PropertyModel;
import org.chromium.ui.modelutil.SimpleRecyclerViewAdapter;
import org.chromium.ui.modelutil.SimpleRecyclerViewAdapter.ViewHolder;

import java.util.List;
import java.util.concurrent.atomic.AtomicInteger;

/** Tests for {@link TabGridItemTouchHelperCallback}. */
@SuppressWarnings("ResultOfMethodCallIgnored")
@RunWith(BaseRobolectricTestRunner.class)
public class TabGridItemTouchHelperCallbackUnitTest {

    private static class TestGridLayoutManager extends GridLayoutManager {
        private final SparseArray<Rect> mItemBounds = new SparseArray<>();
        private @Nullable Runnable mOnScrollCallback;

        TestGridLayoutManager(Context context) {
            super(context, /* spanCount= */ 2);
            // Four cards in a grid layout. Each card is of width 4 and height 4. Both the side
            // gaps and top gaps between adjacent cards are 1.
            mItemBounds.put(POSITION1, new Rect(0, 0, 4, 4));
            mItemBounds.put(POSITION2, new Rect(5, 0, 9, 4));
            mItemBounds.put(POSITION3, new Rect(0, 5, 4, 9));
            mItemBounds.put(POSITION4, new Rect(5, 5, 9, 9));
            mItemBounds.put(GROUP_CARD_POSITION, new Rect(0, 10, 4, 14));
        }

        void setItemBounds(int position, Rect bounds) {
            mItemBounds.put(position, bounds);
        }

        @Override
        public boolean supportsPredictiveItemAnimations() {
            return false;
        }

        @Override
        public int scrollVerticallyBy(
                int dy, RecyclerView.Recycler recycler, RecyclerView.State state) {
            if (mOnScrollCallback != null) {
                mOnScrollCallback.run();
            }
            return 0;
        }

        @Override
        public void onLayoutChildren(RecyclerView.Recycler recycler, RecyclerView.State state) {
            detachAndScrapAttachedViews(recycler);
            for (int i = 0; i < state.getItemCount(); i++) {
                View view = recycler.getViewForPosition(i);
                addView(view);
                Rect bounds = mItemBounds.get(i);
                view.layout(bounds.left, bounds.top, bounds.right, bounds.bottom);
            }
        }
    }

    private static final String TAB1_TITLE = "Tab1";
    private static final String TAB2_TITLE = "Tab2";
    private static final String TAB3_TITLE = "Tab3";
    private static final String TAB4_TITLE = "Tab4";
    private static final int TAB1_ID = 456;
    private static final int TAB2_ID = 789;
    private static final int TAB3_ID = 123;
    private static final int TAB4_ID = 357;
    private static final int POSITION1 = 0;
    private static final int POSITION2 = 1;
    private static final int POSITION3 = 2;
    private static final int POSITION4 = 3;
    private static final int ARCHIVED_MSG_CARD_POSITION = 4;
    private static final int GROUP_CARD_POSITION = 4;
    private static final float THRESHOLD = 2f;
    private static final float MERGE_AREA_THRESHOLD = 0.5f;

    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private Canvas mCanvas;
    @Spy private TabModel mTabModel;
    @Mock private TabActionListener mTabClosedListener;
    @Mock private TabUngrouper mTabUngrouper;
    @Mock private TabGridItemTouchHelperCallback.UngroupBarStatusHandler mUngroupBarStatusHandler;
    @Mock private Profile mProfile;
    @Mock private Tracker mTracker;
    @Mock private TabGroupCreationDialogManager mTabGroupCreationDialogManager;
    @Mock private TabGroupColorViewProvider mTabGroupColorViewProvider;
    @Mock private TabGridItemLongPressOrchestrator mTabGridItemLongPressOrchestrator;

    // The TabModel the callback's lookup returns for every card.
    private @Nullable TabModel mCardTabModel;

    private RecyclerView mRecyclerView;
    private TestGridLayoutManager mGridLayoutManager;
    private SimpleRecyclerViewAdapter mSimpleAdapter;
    private ViewHolder mViewHolder1;
    private ViewHolder mViewHolder2;
    private ViewHolder mViewHolder3;
    private ViewHolder mViewHolder4;
    private View mItemView1;
    private View mItemView2;
    private Tab mTab1;
    private Tab mTab2;
    private Tab mTab3;
    private Tab mTab4;
    private TabGridItemTouchHelperCallback mItemTouchHelperCallback;
    private TabListModel mModel;
    private UserActionTester mActionTester;

    @Before
    public void setUp() {
        mActionTester = new UserActionTester();

        mModel = new TabListModel();
        mSimpleAdapter = new SimpleRecyclerViewAdapter(mModel);
        for (int uiType = UiType.TAB; uiType <= UiType.PINNED_TAB; uiType++) {
            mSimpleAdapter.registerType(
                    uiType, parent -> new View(parent.getContext()), (m, v, k) -> {});
        }

        mTab1 = prepareTab(TAB1_ID, TAB1_TITLE);
        mTab2 = prepareTab(TAB2_ID, TAB2_TITLE);
        mTab3 = prepareTab(TAB3_ID, TAB3_TITLE);
        mTab4 = prepareTab(TAB4_ID, TAB4_TITLE);

        mCardTabModel = mTabModel;
        when(mTabModel.getTabUngrouper()).thenReturn(mTabUngrouper);
        doReturn(mProfile).when(mTabModel).getProfile();
        doReturn(mTab1).when(mTabModel).getTabAt(POSITION1);
        doReturn(mTab2).when(mTabModel).getTabAt(POSITION2);
        doReturn(mTab3).when(mTabModel).getTabAt(POSITION3);
        doReturn(mTab4).when(mTabModel).getTabAt(POSITION4);
        doReturn(mTab1).when(mTabModel).getTabById(TAB1_ID);
        doReturn(mTab2).when(mTabModel).getTabById(TAB2_ID);
        doReturn(mTab3).when(mTabModel).getTabById(TAB3_ID);
        doReturn(mTab4).when(mTabModel).getTabById(TAB4_ID);
        doReturn(4).when(mTabModel).getCount();
        initAndAssertAllProperties();

        setupRecyclerView();

        setupItemTouchHelperCallback(false);
        TrackerFactory.setTrackerForTests(mTracker);
    }

    private void setupRecyclerView() {
        Activity activity = Robolectric.buildActivity(Activity.class).setup().get();
        mRecyclerView = new RecyclerView(activity);
        activity.setContentView(mRecyclerView);
        mGridLayoutManager = spy(new TestGridLayoutManager(activity));
        mRecyclerView.setLayoutManager(mGridLayoutManager);
        mRecyclerView.setAdapter(mSimpleAdapter);
        layoutRecyclerView();

        mViewHolder1 = (ViewHolder) mRecyclerView.findViewHolderForAdapterPosition(POSITION1);
        mViewHolder2 = (ViewHolder) mRecyclerView.findViewHolderForAdapterPosition(POSITION2);
        mViewHolder3 = (ViewHolder) mRecyclerView.findViewHolderForAdapterPosition(POSITION3);
        mViewHolder4 = (ViewHolder) mRecyclerView.findViewHolderForAdapterPosition(POSITION4);
        mItemView1 = mViewHolder1.itemView;
        mItemView2 = mViewHolder2.itemView;
    }

    private void layoutRecyclerView() {
        mRecyclerView.measure(
                View.MeasureSpec.makeMeasureSpec(9, View.MeasureSpec.EXACTLY),
                View.MeasureSpec.makeMeasureSpec(14, View.MeasureSpec.EXACTLY));
        mRecyclerView.layout(/* left= */ 0, /* top= */ 0, /* right= */ 9, /* bottom= */ 14);
    }

    private void runDuringScroll(Runnable action) {
        boolean[] executed = {false};
        mGridLayoutManager.mOnScrollCallback =
                () -> {
                    assertTrue(mRecyclerView.isComputingLayout());
                    action.run();
                    executed[0] = true;
                };
        mRecyclerView.scrollBy(/* x= */ 0, /* y= */ 1);
        mGridLayoutManager.mOnScrollCallback = null;
        assertTrue(executed[0]);
    }

    private void setupItemTouchHelperCallback(boolean isDialog) {
        mItemTouchHelperCallback =
                new TabGridItemTouchHelperCallback(
                        ContextUtils.getApplicationContext(),
                        mTabGroupCreationDialogManager,
                        mModel,
                        card -> mCardTabModel,
                        new TabSwipeHandler(mModel, mTabClosedListener, ""),
                        isDialog ? mUngroupBarStatusHandler : null,
                        "",
                        isDialog ? TabListLayoutType.FLAT : TabListLayoutType.GROUPED,
                        CallbackUtils.emptyRunnable());
        mItemTouchHelperCallback.setupCallback(THRESHOLD, MERGE_AREA_THRESHOLD, THRESHOLD);
        mItemTouchHelperCallback.setRecyclerView(mRecyclerView);
    }

    @After
    public void tearDown() {
        mActionTester.tearDown();
    }

    @Test
    public void onStartDraggingTab() {
        assertThat(
                mModel.get(0).model.get(CardProperties.CARD_ANIMATION_STATUS),
                equalTo(AnimationStatus.CARD_RESTORE));
        assertThat(mModel.get(0).model.get(CARD_ALPHA), equalTo(1f));

        mItemTouchHelperCallback.onSelectedChanged(mViewHolder1, ItemTouchHelper.ACTION_STATE_DRAG);

        assertThat(
                mModel.get(0).model.get(CardProperties.CARD_ANIMATION_STATUS),
                equalTo(AnimationStatus.SELECTED_CARD_ZOOM_IN));
        assertThat(mModel.get(0).model.get(CARD_ALPHA), equalTo(0.8f));
    }

    @Test
    public void onSwipeTab_Delete() {
        mItemTouchHelperCallback.onSwiped(mViewHolder1, POSITION1);

        verify(mTabClosedListener).run(mItemView1, TAB1_ID, /* triggeringMotion= */ null);
    }

    @Test
    public void onSwipeTabGroupCard_UpdatesCardAlpha() {
        // A tab group card is not addressable by tab ID, so re-resolving the card model from the
        // view holder's tab ID would silently drop the alpha update for this card.
        PropertyModel groupCardModel =
                new PropertyModel.Builder(TabProperties.ALL_KEYS_TAB_GRID)
                        .with(TabProperties.TAB_ID, TAB1_ID)
                        .with(TabProperties.TAB_GROUP_HEADER_ID, Token.createRandom())
                        .with(CARD_ANIMATION_STATUS, AnimationStatus.CARD_RESTORE)
                        .with(CARD_ALPHA, 1f)
                        .with(CARD_TYPE, ModelType.TAB_GROUP)
                        .build();
        mModel.add(new ListItem(UiType.TAB, groupCardModel));
        layoutRecyclerView();
        ViewHolder groupCardViewHolder =
                (ViewHolder) mRecyclerView.findViewHolderForAdapterPosition(GROUP_CARD_POSITION);

        // Swipe by half the dismiss threshold, so alpha becomes 1f - 0.8f * (1f / 2f).
        mItemTouchHelperCallback.onChildDraw(
                mCanvas,
                mRecyclerView,
                groupCardViewHolder,
                /* dX= */ 1f,
                /* dY= */ 0f,
                ItemTouchHelper.ACTION_STATE_SWIPE,
                /* isCurrentlyActive= */ true);

        assertEquals(0.6f, groupCardModel.get(CARD_ALPHA), /* delta= */ 0.001f);
    }

    @Test
    public void onReleaseTab_NoMerge() {
        // Simulate the selection of card#1 in TabListModel.
        mModel.get(0)
                .model
                .set(CardProperties.CARD_ANIMATION_STATUS, AnimationStatus.SELECTED_CARD_ZOOM_IN);
        mModel.get(0).model.set(CARD_ALPHA, 0.8f);
        mItemTouchHelperCallback.setSelectedTabIndexForTesting(POSITION1);

        mItemTouchHelperCallback.onSelectedChanged(mViewHolder1, ItemTouchHelper.ACTION_STATE_IDLE);

        assertThat(
                mModel.get(0).model.get(CardProperties.CARD_ANIMATION_STATUS),
                equalTo(AnimationStatus.SELECTED_CARD_ZOOM_OUT));
        assertThat(mModel.get(0).model.get(CARD_ALPHA), equalTo(1f));
        assertThat(
                mModel.get(1).model.get(CardProperties.CARD_ANIMATION_STATUS),
                equalTo(AnimationStatus.CARD_RESTORE));
        assertThat(mModel.get(1).model.get(CARD_ALPHA), equalTo(1f));
    }

    @Test
    public void onReleaseTab_MovedDuringDrag() {
        // Start dragging card at position 1 (tab 2).
        mItemTouchHelperCallback.onSelectedChanged(mViewHolder2, ItemTouchHelper.ACTION_STATE_DRAG);
        assertThat(
                mModel.get(POSITION2).model.get(CardProperties.CARD_ANIMATION_STATUS),
                equalTo(AnimationStatus.SELECTED_CARD_ZOOM_IN));
        assertThat(mModel.get(POSITION2).model.get(CARD_ALPHA), equalTo(0.8f));

        // Simulate the tab being pinned or moved to index 0 during drag.
        mModel.move(POSITION2, POSITION1);

        // Now release drag.
        mItemTouchHelperCallback.onSelectedChanged(mViewHolder2, ItemTouchHelper.ACTION_STATE_IDLE);

        // Tab 2 (now at position 0) should be unzoomed/deselected.
        assertThat(
                mModel.get(POSITION1).model.get(CardProperties.CARD_ANIMATION_STATUS),
                equalTo(AnimationStatus.SELECTED_CARD_ZOOM_OUT));
        assertThat(mModel.get(POSITION1).model.get(CARD_ALPHA), equalTo(1f));

        // Tab 1 (now at position 1) should remain unaffected.
        assertThat(
                mModel.get(POSITION2).model.get(CardProperties.CARD_ANIMATION_STATUS),
                equalTo(AnimationStatus.CARD_RESTORE));
        assertThat(mModel.get(POSITION2).model.get(CARD_ALPHA), equalTo(1f));
    }

    @Test
    public void onReleaseTabGroupCard_MovedDuringDrag() {
        // Add a TAB_GROUP card at index 4 (GROUP_CARD_POSITION).
        PropertyModel groupCardModel =
                new PropertyModel.Builder(TabProperties.ALL_KEYS_TAB_GRID)
                        .with(TabProperties.TAB_ID, TAB3_ID)
                        .with(TabProperties.TAB_GROUP_HEADER_ID, Token.createRandom())
                        .with(CARD_ANIMATION_STATUS, AnimationStatus.CARD_RESTORE)
                        .with(CARD_ALPHA, 1f)
                        .with(CARD_TYPE, ModelType.TAB_GROUP)
                        .build();
        mModel.add(new ListItem(UiType.TAB, groupCardModel));
        layoutRecyclerView();
        ViewHolder groupCardViewHolder =
                (ViewHolder) mRecyclerView.findViewHolderForAdapterPosition(GROUP_CARD_POSITION);

        // Start dragging group card at position 4.
        mItemTouchHelperCallback.onSelectedChanged(
                groupCardViewHolder, ItemTouchHelper.ACTION_STATE_DRAG);
        assertThat(
                groupCardModel.get(CardProperties.CARD_ANIMATION_STATUS),
                equalTo(AnimationStatus.SELECTED_CARD_ZOOM_IN));
        assertThat(groupCardModel.get(CARD_ALPHA), equalTo(0.8f));

        // Simulate group card being moved to index 0 during drag.
        mModel.move(GROUP_CARD_POSITION, POSITION1);

        // Release drag.
        mItemTouchHelperCallback.onSelectedChanged(
                groupCardViewHolder, ItemTouchHelper.ACTION_STATE_IDLE);

        // Group card (now at index 0) should be unzoomed/deselected via model lookup.
        assertThat(
                mModel.get(POSITION1).model.get(CardProperties.CARD_ANIMATION_STATUS),
                equalTo(AnimationStatus.SELECTED_CARD_ZOOM_OUT));
        assertThat(mModel.get(POSITION1).model.get(CARD_ALPHA), equalTo(1f));
    }

    @Test
    public void onReleaseTab_NoMergeCollaboration() {
        // Dragged object is a collaboration.
        when(mTabGroupColorViewProvider.hasCollaborationId()).thenReturn(true);
        mViewHolder1.model.set(
                TabProperties.TAB_GROUP_COLOR_VIEW_PROVIDER, mTabGroupColorViewProvider);

        // Simulate the selection of card#1 in TabListModel.
        mModel.get(0)
                .model
                .set(CardProperties.CARD_ANIMATION_STATUS, AnimationStatus.SELECTED_CARD_ZOOM_IN);
        mModel.get(0).model.set(CARD_ALPHA, 0.8f);
        mItemTouchHelperCallback.setSelectedTabIndexForTesting(POSITION1);

        // Simulate hovering on card#2.
        mModel.get(1)
                .model
                .set(CardProperties.CARD_ANIMATION_STATUS, AnimationStatus.HOVERED_CARD_ZOOM_IN);
        mItemTouchHelperCallback.setHoveredTabIndexForTesting(POSITION2);

        mItemTouchHelperCallback.onSelectedChanged(mViewHolder1, ItemTouchHelper.ACTION_STATE_IDLE);

        verify(mTabModel, never()).mergeListOfTabsToGroup(any(), any(), anyInt());
        verify(mGridLayoutManager, never()).removeView(any());
    }

    @Test
    public void onReleaseTab_MergeBackward() {
        // Simulate the selection of card#1 in TabListModel.
        mModel.get(0)
                .model
                .set(CardProperties.CARD_ANIMATION_STATUS, AnimationStatus.SELECTED_CARD_ZOOM_IN);
        mModel.get(0).model.set(CARD_ALPHA, 0.8f);
        mItemTouchHelperCallback.setSelectedTabIndexForTesting(POSITION1);

        // Simulate hovering on card#2.
        mModel.get(1)
                .model
                .set(CardProperties.CARD_ANIMATION_STATUS, AnimationStatus.HOVERED_CARD_ZOOM_IN);
        mItemTouchHelperCallback.setHoveredTabIndexForTesting(POSITION2);

        mItemTouchHelperCallback.onSelectedChanged(mViewHolder1, ItemTouchHelper.ACTION_STATE_IDLE);

        verify(mTabModel)
                .mergeListOfTabsToGroup(
                        List.of(mTab1),
                        mTab2,
                        TabGroupMergeNotificationType.NOTIFY_IF_NOT_NEW_GROUP);
        verify(mGridLayoutManager).removeView(mItemView1);
        verify(mTracker).notifyEvent(eq(EventConstants.TAB_DRAG_AND_DROP_TO_GROUP));
        assertThat(
                mModel.get(1).model.get(CardProperties.CARD_ANIMATION_STATUS),
                equalTo(AnimationStatus.HOVERED_CARD_ZOOM_OUT));
        assertThat(
                mModel.get(0).model.get(CardProperties.CARD_ANIMATION_STATUS),
                equalTo(AnimationStatus.SELECTED_CARD_ZOOM_OUT));
        assertThat(mModel.get(0).model.get(CARD_ALPHA), equalTo(1f));
    }

    @Test
    public void onReleaseTab_Merge_NotAttachedToWindow() {
        // Simulate the selection of card#1 in TabListModel.
        mModel.get(0)
                .model
                .set(CardProperties.CARD_ANIMATION_STATUS, AnimationStatus.SELECTED_CARD_ZOOM_IN);
        mModel.get(0).model.set(CARD_ALPHA, 0.8f);
        mItemTouchHelperCallback.setSelectedTabIndexForTesting(POSITION1);

        // Simulate hovering on card#2.
        mModel.get(1)
                .model
                .set(CardProperties.CARD_ANIMATION_STATUS, AnimationStatus.HOVERED_CARD_ZOOM_IN);
        mItemTouchHelperCallback.setHoveredTabIndexForTesting(POSITION2);

        ((ViewGroup) mRecyclerView.getParent()).removeView(mRecyclerView);

        mItemTouchHelperCallback.onSelectedChanged(mViewHolder1, ItemTouchHelper.ACTION_STATE_IDLE);

        verify(mTabModel)
                .mergeListOfTabsToGroup(
                        List.of(mTab1),
                        mTab2,
                        TabGroupMergeNotificationType.NOTIFY_IF_NOT_NEW_GROUP);
        verify(mGridLayoutManager, never()).removeView(mItemView1);
        verify(mTracker).notifyEvent(eq(EventConstants.TAB_DRAG_AND_DROP_TO_GROUP));
        assertThat(
                mModel.get(1).model.get(CardProperties.CARD_ANIMATION_STATUS),
                equalTo(AnimationStatus.HOVERED_CARD_ZOOM_OUT));
        assertThat(
                mModel.get(0).model.get(CardProperties.CARD_ANIMATION_STATUS),
                equalTo(AnimationStatus.SELECTED_CARD_ZOOM_OUT));
    }

    @Test
    public void onReleaseTab_MergeForward() {
        // Simulate the selection of card#2 in TabListModel.
        mModel.get(1)
                .model
                .set(CardProperties.CARD_ANIMATION_STATUS, AnimationStatus.SELECTED_CARD_ZOOM_IN);
        mModel.get(1).model.set(CARD_ALPHA, 0.8f);
        mItemTouchHelperCallback.setSelectedTabIndexForTesting(POSITION2);

        // Simulate hovering on card#1.
        mModel.get(0)
                .model
                .set(CardProperties.CARD_ANIMATION_STATUS, AnimationStatus.HOVERED_CARD_ZOOM_IN);
        mItemTouchHelperCallback.setHoveredTabIndexForTesting(POSITION1);

        mItemTouchHelperCallback.onSelectedChanged(mViewHolder2, ItemTouchHelper.ACTION_STATE_IDLE);

        verify(mGridLayoutManager).removeView(mItemView2);
        verify(mTabModel)
                .mergeListOfTabsToGroup(
                        List.of(mTab2),
                        mTab1,
                        TabGroupMergeNotificationType.NOTIFY_IF_NOT_NEW_GROUP);
        verify(mTracker).notifyEvent(eq(EventConstants.TAB_DRAG_AND_DROP_TO_GROUP));
        assertThat(
                mModel.get(0).model.get(CardProperties.CARD_ANIMATION_STATUS),
                equalTo(AnimationStatus.HOVERED_CARD_ZOOM_OUT));
    }

    @Test
    public void onReleaseTab_Merge_CleanOut() {
        // Simulate the selection of card#2 in TabListModel.
        mItemTouchHelperCallback.setSelectedTabIndexForTesting(POSITION2);

        // Simulate hovering on card#1.
        mItemTouchHelperCallback.setHoveredTabIndexForTesting(POSITION1);

        // Simulate that the recyclerView is cleaned out when the drop-to-merge happens.
        mModel.clear();
        layoutRecyclerView();

        mItemTouchHelperCallback.onSelectedChanged(mViewHolder2, ItemTouchHelper.ACTION_STATE_IDLE);

        verify(mGridLayoutManager, never()).removeView(mItemView2);
        verify(mTabModel, never()).mergeListOfTabsToGroup(any(), any(), anyInt());
        verify(mTracker, never()).notifyEvent(eq(EventConstants.TAB_DRAG_AND_DROP_TO_GROUP));
    }

    @Test
    public void onReleaseTab_Merge_Scrolling() {
        // Simulate the selection of card#2 in TabListModel.
        mItemTouchHelperCallback.setSelectedTabIndexForTesting(POSITION2);

        // Simulate hovering on card#1.
        mItemTouchHelperCallback.setHoveredTabIndexForTesting(POSITION1);

        // Simulate that the recyclerView is scrolling when the drop-to-merge happens.
        runDuringScroll(
                () ->
                        mItemTouchHelperCallback.onSelectedChanged(
                                mViewHolder2, ItemTouchHelper.ACTION_STATE_IDLE));

        verify(mGridLayoutManager, never()).removeView(mItemView2);
        verify(mTabModel, never()).mergeListOfTabsToGroup(any(), any(), anyInt());
        verify(mTracker, never()).notifyEvent(eq(EventConstants.TAB_DRAG_AND_DROP_TO_GROUP));
    }

    @Test
    public void onReleaseTab_UngroupBar_Hide() {
        setupItemTouchHelperCallback(true);

        mItemTouchHelperCallback.onSelectedChanged(mViewHolder1, ItemTouchHelper.ACTION_STATE_IDLE);

        verify(mUngroupBarStatusHandler)
                .updateUngroupBarStatus(TabGridDialogView.UngroupBarStatus.HIDE);
    }

    @Test
    public void onReleaseTab_Ungroup() {
        setupItemTouchHelperCallback(true);
        mItemTouchHelperCallback.setUnGroupTabIndexForTesting(POSITION1);

        mItemTouchHelperCallback.onSelectedChanged(mViewHolder1, ItemTouchHelper.ACTION_STATE_IDLE);

        verify(mTabUngrouper)
                .ungroupTabs(
                        List.of(mTabModel.getTabById(TAB1_ID)),
                        /* trailing= */ true,
                        /* allowDialog= */ true);
        verify(mUngroupBarStatusHandler)
                .updateUngroupBarStatus(TabGridDialogView.UngroupBarStatus.HIDE);
        verify(mGridLayoutManager).removeView(mItemView1);
    }

    @Test
    public void onReleaseTab_Ungroup_Scrolling() {
        setupItemTouchHelperCallback(true);
        mItemTouchHelperCallback.setUnGroupTabIndexForTesting(POSITION1);

        // Simulate that the recyclerView is scrolling when the drop-to-ungroup happens.
        runDuringScroll(
                () ->
                        mItemTouchHelperCallback.onSelectedChanged(
                                mViewHolder1, ItemTouchHelper.ACTION_STATE_IDLE));

        verify(mTabUngrouper, never())
                .ungroupTabs(
                        List.of(mTabModel.getTabById(TAB1_ID)),
                        /* trailing= */ true,
                        /* allowDialog= */ true);
        verify(mUngroupBarStatusHandler)
                .updateUngroupBarStatus(TabGridDialogView.UngroupBarStatus.HIDE);
        verify(mGridLayoutManager, never()).removeView(mItemView1);
    }

    @Test
    public void onReleaseTab_Ungroup_CleanOut() {
        setupItemTouchHelperCallback(true);
        mItemTouchHelperCallback.setUnGroupTabIndexForTesting(POSITION1);

        // Simulate that the recyclerView is cleaned out when the drop-to-ungroup happens.
        mModel.clear();
        layoutRecyclerView();

        mItemTouchHelperCallback.onSelectedChanged(mViewHolder1, ItemTouchHelper.ACTION_STATE_IDLE);

        verify(mTabUngrouper, never())
                .ungroupTabs(
                        List.of(mTabModel.getTabById(TAB1_ID)),
                        /* trailing= */ true,
                        /* allowDialog= */ true);
        verify(mUngroupBarStatusHandler)
                .updateUngroupBarStatus(TabGridDialogView.UngroupBarStatus.HIDE);
        verify(mGridLayoutManager, never()).removeView(mItemView1);
    }

    @Test
    public void onReleaseTab_Ungroup_NoTabModelForCard() {
        setupItemTouchHelperCallback(true);
        mItemTouchHelperCallback.setUnGroupTabIndexForTesting(POSITION1);
        mCardTabModel = null;

        mItemTouchHelperCallback.onSelectedChanged(mViewHolder1, ItemTouchHelper.ACTION_STATE_IDLE);

        verify(mTabUngrouper, never()).ungroupTabs(any(), anyBoolean(), anyBoolean());
        verify(mGridLayoutManager, never()).removeView(mItemView1);
        assertEquals(0, mActionTester.getActionCount("TabGrid.Drag.RemoveFromGroup."));
    }

    @Test
    public void onDragTab_Hovered_Gts_OneCollaborationCannotDrop() {
        when(mTabGroupColorViewProvider.hasCollaborationId()).thenReturn(true);
        mViewHolder1.model.set(
                TabProperties.TAB_GROUP_COLOR_VIEW_PROVIDER, mTabGroupColorViewProvider);
        // Drag card#1 rightwards to hover on card#2. We cannot drop a collaboration over a normal
        // tab or it will be destroyed.
        verifyDrag(mViewHolder1, 5, 0, POSITION2, AnimationStatus.CARD_RESTORE);
        // Drag card#2 leftwards to hover on card#1. This is still allowed as we can add tabs to a
        // collaboration.
        verifyDrag(mViewHolder2, -5, 0, POSITION1, AnimationStatus.HOVERED_CARD_ZOOM_IN);
    }

    @Test
    public void onDragTab_Hovered_Gts_TwoCollaborationCannotDrop() {
        when(mTabGroupColorViewProvider.hasCollaborationId()).thenReturn(true);
        mViewHolder1.model.set(
                TabProperties.TAB_GROUP_COLOR_VIEW_PROVIDER, mTabGroupColorViewProvider);
        mViewHolder2.model.set(
                TabProperties.TAB_GROUP_COLOR_VIEW_PROVIDER, mTabGroupColorViewProvider);

        // Merging collaborations is not allowed. Neither of these should work.
        verifyDrag(mViewHolder1, 5, 0, POSITION2, AnimationStatus.CARD_RESTORE);
        verifyDrag(mViewHolder2, -5, 0, POSITION1, AnimationStatus.CARD_RESTORE);
    }

    @Test
    public void onDragTab_Hovered_Gts_Horizontal() {
        // Drag card#1 rightwards to hover on card#2.
        verifyDrag(mViewHolder1, 5, 0, POSITION2, AnimationStatus.HOVERED_CARD_ZOOM_IN);
        // Drag card#2 leftwards to hover on card#1.
        verifyDrag(mViewHolder2, -5, 0, POSITION1, AnimationStatus.HOVERED_CARD_ZOOM_IN);
    }

    @Test
    public void onDragTab_Hovered_Gts_Vertical() {
        // Drag card#1 downwards to hover on card#3.
        verifyDrag(mViewHolder1, 0, 5, POSITION3, AnimationStatus.HOVERED_CARD_ZOOM_IN);
        // Drag card#3 upwards to hover on card#1.
        verifyDrag(mViewHolder3, 0, -5, POSITION1, AnimationStatus.HOVERED_CARD_ZOOM_IN);
    }

    @Test
    public void onDragTab_Hovered_Gts_Diagonal() {
        // Drag card#1 diagonally to hover on card#4.
        verifyDrag(mViewHolder1, 5, 5, POSITION4, AnimationStatus.HOVERED_CARD_ZOOM_IN);
        // Drag card#4 diagonally to hover on card#1.
        verifyDrag(mViewHolder4, -5, -5, POSITION1, AnimationStatus.HOVERED_CARD_ZOOM_IN);
        // Drag card#2 diagonally to hover on card#3.
        verifyDrag(mViewHolder2, -5, 5, POSITION3, AnimationStatus.HOVERED_CARD_ZOOM_IN);
        // Drag card#3 diagonally to hover on card#2.
        verifyDrag(mViewHolder3, 5, -5, POSITION2, AnimationStatus.HOVERED_CARD_ZOOM_IN);
    }

    @Test
    public void onDragTab_NotHovered_Gts_Horizontal() {
        // With merge threshold equal to 50% of the overlapped area, the following dX should never
        // trigger hovering.
        verifyDrag(mViewHolder1, 3, 0, POSITION2, AnimationStatus.CARD_RESTORE);
        verifyDrag(mViewHolder2, -3, 0, POSITION1, AnimationStatus.CARD_RESTORE);
        // With merge threshold equal to 50% of the overlapped area, the following dX should never
        // trigger hovering.
        verifyDrag(mViewHolder1, 7, 0, POSITION2, AnimationStatus.CARD_RESTORE);
        verifyDrag(mViewHolder2, -7, 0, POSITION1, AnimationStatus.CARD_RESTORE);
    }

    @Test
    public void onDragTab_NotHovered_Gts_Vertical() {
        // With merge threshold equal to 50% of the overlapped area, the following dX should never
        // trigger hovering.
        verifyDrag(mViewHolder1, 0, 3, POSITION3, AnimationStatus.CARD_RESTORE);
        verifyDrag(mViewHolder3, 0, -3, POSITION1, AnimationStatus.CARD_RESTORE);
        // With merge threshold equal to 50% of the overlapped area, the following dX should never
        // trigger hovering.
        verifyDrag(mViewHolder1, 0, 7, POSITION3, AnimationStatus.CARD_RESTORE);
        verifyDrag(mViewHolder3, 0, -7, POSITION1, AnimationStatus.CARD_RESTORE);
    }

    @Test
    public void onDragTab_NotHovered_Gts_Diagonal() {
        // With merge threshold equal to 50% of the overlapped area, the following dX should never
        // trigger hovering.
        verifyDrag(mViewHolder1, 3, 4, POSITION4, AnimationStatus.CARD_RESTORE);
        verifyDrag(mViewHolder1, 4, 3, POSITION4, AnimationStatus.CARD_RESTORE);
        verifyDrag(mViewHolder4, -4, -3, POSITION1, AnimationStatus.CARD_RESTORE);
        verifyDrag(mViewHolder4, -3, -4, POSITION1, AnimationStatus.CARD_RESTORE);
        // With merge threshold equal to 50% of the overlapped area, the following dX should never
        // trigger hovering.
        verifyDrag(mViewHolder1, 7, 6, POSITION4, AnimationStatus.CARD_RESTORE);
        verifyDrag(mViewHolder1, 6, 7, POSITION4, AnimationStatus.CARD_RESTORE);
        verifyDrag(mViewHolder4, -6, -7, POSITION1, AnimationStatus.CARD_RESTORE);
        verifyDrag(mViewHolder4, -7, -6, POSITION1, AnimationStatus.CARD_RESTORE);
    }

    @Test
    public void onDragTab_Restore_Hovered_Gts() {
        // Simulate the process of hovering card#1 on card#2.
        verifyDrag(mViewHolder1, 5, 0, POSITION2, AnimationStatus.HOVERED_CARD_ZOOM_IN);
        // Continue to drag card#1 horizontally so that it is no longer hovering on card#2.
        verifyDrag(mViewHolder1, 10, 0, POSITION2, AnimationStatus.HOVERED_CARD_ZOOM_OUT);

        // Simulate the process of hovering card#1 on card#3.
        verifyDrag(mViewHolder1, 0, 5, POSITION3, AnimationStatus.HOVERED_CARD_ZOOM_IN);
        // Continue to drag card#1 vertically so that it is no longer hovering on card#3.
        verifyDrag(mViewHolder1, 0, 10, POSITION3, AnimationStatus.HOVERED_CARD_ZOOM_OUT);

        // Simulate the process of hovering card#1 on card#4.
        verifyDrag(mViewHolder1, 5, 5, POSITION4, AnimationStatus.HOVERED_CARD_ZOOM_IN);
        // Continue to drag card#1 diagonally so that it is no longer hovering on card#4.
        verifyDrag(mViewHolder1, 10, 10, POSITION4, AnimationStatus.HOVERED_CARD_ZOOM_OUT);
    }

    @Test
    public void onDragTab_Hovered_NonGts() {
        // Suppose drag happens in components other than GTS.
        setupItemTouchHelperCallback(true);

        // Hovering shouldn't make any difference.
        verifyDrag(mViewHolder1, 5, 0, POSITION2, AnimationStatus.CARD_RESTORE);
        verifyDrag(mViewHolder2, -5, 0, POSITION1, AnimationStatus.CARD_RESTORE);

        verifyDrag(mViewHolder1, 0, 5, POSITION3, AnimationStatus.CARD_RESTORE);
        verifyDrag(mViewHolder3, 0, -5, POSITION1, AnimationStatus.CARD_RESTORE);

        verifyDrag(mViewHolder1, 5, 5, POSITION4, AnimationStatus.CARD_RESTORE);
        verifyDrag(mViewHolder4, -5, -5, POSITION1, AnimationStatus.CARD_RESTORE);
    }

    @Test
    public void onDragTab_Ungroup() {
        setupItemTouchHelperCallback(true);

        // Simulate dragging card#1 down to the ungroup bar.
        mItemTouchHelperCallback.setSelectedTabIndexForTesting(POSITION1);
        mItemTouchHelperCallback.onChildDraw(
                mCanvas,
                mRecyclerView,
                mViewHolder1,
                0,
                12,
                ItemTouchHelper.ACTION_STATE_DRAG,
                true);

        verify(mUngroupBarStatusHandler)
                .updateUngroupBarStatus(TabGridDialogView.UngroupBarStatus.HOVERED);

        // Simulate dragging card#3 down to the ungroup bar.
        mItemTouchHelperCallback.onChildDraw(
                mCanvas,
                mRecyclerView,
                mViewHolder1,
                0,
                4,
                ItemTouchHelper.ACTION_STATE_DRAG,
                true);

        verify(mUngroupBarStatusHandler)
                .updateUngroupBarStatus(TabGridDialogView.UngroupBarStatus.HOVERED);
    }

    @Test
    public void onDragTab_NotUngroup() {
        setupItemTouchHelperCallback(true);

        // With recyclerview bottom equal to 14 and ungroup threshold equal to 2, any drag with
        // itemview.bottom + dY <= 12 should never trigger ungroup.
        mItemTouchHelperCallback.setSelectedTabIndexForTesting(POSITION1);
        mItemTouchHelperCallback.onChildDraw(
                mCanvas,
                mRecyclerView,
                mViewHolder1,
                0,
                6,
                ItemTouchHelper.ACTION_STATE_DRAG,
                true);

        // Simulate dragging card#3 down to the ungroup bar.
        mItemTouchHelperCallback.setSelectedTabIndexForTesting(POSITION3);
        mItemTouchHelperCallback.onChildDraw(
                mCanvas,
                mRecyclerView,
                mViewHolder3,
                0,
                1,
                ItemTouchHelper.ACTION_STATE_DRAG,
                true);

        verify(mUngroupBarStatusHandler, times(2))
                .updateUngroupBarStatus(TabGridDialogView.UngroupBarStatus.SHOW);

        verify(mUngroupBarStatusHandler, never())
                .updateUngroupBarStatus(TabGridDialogView.UngroupBarStatus.HOVERED);
    }

    @Test
    public void onDragTab_AfterRelease() {
        setupItemTouchHelperCallback(true);

        // Simulate that drop is finished, but there are some extra onChildDraw calls.
        mItemTouchHelperCallback.setSelectedTabIndexForTesting(TabModel.INVALID_TAB_INDEX);

        // Simulate dragging the tab down to the ungroup bar.
        mItemTouchHelperCallback.onChildDraw(
                mCanvas,
                mRecyclerView,
                mViewHolder1,
                0,
                8,
                ItemTouchHelper.ACTION_STATE_DRAG,
                true);

        verify(mUngroupBarStatusHandler, never()).updateUngroupBarStatus(anyInt());
    }

    private void clearViewBeforePost() {
        setupItemTouchHelperCallback(/* isDialog= */ false);
        // Simulate that when the dragging animation ends, the recyclerView is in an inconsistent
        // state: recyclerView should be cleaned out, yet the animated view is stale.
        mItemTouchHelperCallback.setCurrentActionStateForTesting(ItemTouchHelper.ACTION_STATE_DRAG);
        mRecyclerView.suppressLayout(/* suppress= */ true);
        mModel.clear();

        mItemTouchHelperCallback.clearView(mRecyclerView, mViewHolder1);
    }

    @Test
    public void onDraggingAnimationEnd_Stale() {
        clearViewBeforePost();
        RobolectricUtil.runAllBackgroundAndUi();

        verify(mGridLayoutManager).removeView(mItemView1);
    }

    @Test
    public void onDraggingAnimationEnd_NoParent() {
        clearViewBeforePost();

        mRecyclerView.removeView(mItemView1);

        RobolectricUtil.runAllBackgroundAndUi();

        verify(mGridLayoutManager, never()).removeView(mItemView1);
    }

    @Test
    public void onDraggingAnimationEnd_Stale_NoLayoutManager() {
        clearViewBeforePost();

        mRecyclerView.setLayoutManager(null);

        RobolectricUtil.runAllBackgroundAndUi();

        verify(mGridLayoutManager, never()).removeView(mItemView1);
    }

    @Test
    public void onDraggingAnimationEnd_Stale_HasNoRvItems() {
        clearViewBeforePost();

        mRecyclerView.removeAllViews();

        RobolectricUtil.runAllBackgroundAndUi();

        verify(mGridLayoutManager, never()).removeView(mItemView1);
    }

    @Test
    public void onDraggingAnimationEnd_Stale_HasAdapterItems() {
        clearViewBeforePost();

        addTabInfoModel(mTab1);

        RobolectricUtil.runAllBackgroundAndUi();

        verify(mGridLayoutManager, never()).removeView(mItemView1);
    }

    @Test
    public void onDraggingAnimationEnd_Stale_NoAdapter() {
        clearViewBeforePost();

        mRecyclerView.setAdapter(null);

        RobolectricUtil.runAllBackgroundAndUi();

        verify(mGridLayoutManager, never()).removeView(mItemView1);
    }

    @Test
    public void messageItemNotDraggable() {
        ViewHolder iphViewHolder = createViewHolder(UiType.IPH_MESSAGE);
        setupItemTouchHelperCallback(false);
        assertFalse(mItemTouchHelperCallback.hasDragFlagForTesting(mRecyclerView, iphViewHolder));

        ViewHolder reauthViewHolder = createViewHolder(UiType.INCOGNITO_REAUTH_PROMO_MESSAGE);
        setupItemTouchHelperCallback(false);
        assertFalse(
                mItemTouchHelperCallback.hasDragFlagForTesting(mRecyclerView, reauthViewHolder));

        ViewHolder suggestionViewHolder =
                createViewHolder(UiType.TAB_GROUP_SUGGESTION_MESSAGE, mock(PropertyModel.class));
        setupItemTouchHelperCallback(false);
        assertFalse(
                mItemTouchHelperCallback.hasDragFlagForTesting(
                        mRecyclerView, suggestionViewHolder));
    }

    @Test
    public void messageItemSwipeable() {
        ViewHolder iphViewHolder = createViewHolder(UiType.IPH_MESSAGE);
        setupItemTouchHelperCallback(false);
        assertTrue(mItemTouchHelperCallback.hasSwipeFlagForTesting(mRecyclerView, iphViewHolder));
    }

    @Test
    public void messageItemSwipeable_archivedTabsMessageNotSwipeable() {
        PropertyModel model = mock(PropertyModel.class);
        when(model.get(MESSAGE_TYPE)).thenReturn(MessageType.ARCHIVED_TABS_MESSAGE);
        ViewHolder archivedViewHolder = createViewHolder(UiType.ARCHIVED_TABS_MESSAGE, model);

        setupItemTouchHelperCallback(false);
        assertFalse(
                mItemTouchHelperCallback.hasSwipeFlagForTesting(mRecyclerView, archivedViewHolder));
    }

    @Test
    public void messageItemSwipeable_pinnedTabNotSwipeable() {
        mViewHolder1.model.set(IS_PINNED, true);

        setupItemTouchHelperCallback(false);
        assertFalse(mItemTouchHelperCallback.hasSwipeFlagForTesting(mRecyclerView, mViewHolder1));
    }

    @Test
    public void messageItemNotDropable() {
        ViewHolder iphViewHolder = createViewHolder(UiType.IPH_MESSAGE);
        setupItemTouchHelperCallback(false);
        assertFalse(
                mItemTouchHelperCallback.canDropOver(mRecyclerView, mViewHolder2, iphViewHolder));
    }

    @Test
    public void dropItemOnTabArchivalMessageCardItem() {
        PropertyModel model =
                new PropertyModel.Builder(MessageCardViewProperties.ALL_KEYS)
                        .with(MESSAGE_TYPE, MessageType.ARCHIVED_TABS_MESSAGE)
                        .with(CARD_TYPE, UiType.ARCHIVED_TABS_IPH_MESSAGE)
                        .build();

        ViewHolder viewHolder = createViewHolder(UiType.TAB, model);
        setupItemTouchHelperCallback(false);
        assertTrue(mItemTouchHelperCallback.canDropOver(mRecyclerView, viewHolder, mViewHolder1));
    }

    @Test
    public void tabItemsAreDropable() {
        setupItemTouchHelperCallback(false);
        assertTrue(mItemTouchHelperCallback.canDropOver(mRecyclerView, mViewHolder2, mViewHolder1));
    }

    @Test(expected = AssertionError.class)
    public void messageItemOnMoveFail() {
        ViewHolder iphViewHolder = createViewHolder(UiType.IPH_MESSAGE);
        setupItemTouchHelperCallback(false);
        mItemTouchHelperCallback.onMove(mRecyclerView, iphViewHolder, mViewHolder2);
    }

    @Test
    public void largeMessageItemNotDraggable() {
        ViewHolder reauthViewHolder = createViewHolder(UiType.INCOGNITO_REAUTH_PROMO_MESSAGE);
        setupItemTouchHelperCallback(false);
        assertFalse(
                mItemTouchHelperCallback.hasDragFlagForTesting(mRecyclerView, reauthViewHolder));
    }

    @Test
    public void largeMessageItemSwipeable() {
        ViewHolder reauthViewHolder = createViewHolder(UiType.INCOGNITO_REAUTH_PROMO_MESSAGE);
        setupItemTouchHelperCallback(false);
        assertTrue(
                mItemTouchHelperCallback.hasSwipeFlagForTesting(mRecyclerView, reauthViewHolder));
    }

    @Test
    public void largeMessageItemNotDropable() {
        ViewHolder reauthViewHolder = createViewHolder(UiType.INCOGNITO_REAUTH_PROMO_MESSAGE);
        setupItemTouchHelperCallback(false);
        assertFalse(
                mItemTouchHelperCallback.canDropOver(
                        mRecyclerView, mViewHolder2, reauthViewHolder));
    }

    @Test(expected = AssertionError.class)
    public void largeMessageItemOnMoveFail() {
        ViewHolder reauthViewHolder = createViewHolder(UiType.INCOGNITO_REAUTH_PROMO_MESSAGE);
        setupItemTouchHelperCallback(false);
        mItemTouchHelperCallback.onMove(mRecyclerView, reauthViewHolder, mViewHolder2);
    }

    @Test
    public void onLongPress_blockNextAction() {
        // Simulate the selection of card#1 in TabListModel.
        mItemTouchHelperCallback.setSelectedTabIndexForTesting(POSITION1);

        mItemTouchHelperCallback.onSelectedChanged(mViewHolder1, ItemTouchHelper.ACTION_STATE_IDLE);

        assertTrue(mItemTouchHelperCallback.shouldBlockAction());
    }

    @Test
    public void onLongPressWithDrag_dontBlockNextAction() {
        // Simulate the selection of card#1 in TabListModel.
        mItemTouchHelperCallback.setSelectedTabIndexForTesting(POSITION1);

        // Pretend a drag started.
        mItemTouchHelperCallback.onChildDraw(
                mCanvas,
                mRecyclerView,
                mViewHolder1,
                10,
                5,
                ItemTouchHelper.ACTION_STATE_DRAG,
                true);

        mItemTouchHelperCallback.onSelectedChanged(mViewHolder1, ItemTouchHelper.ACTION_STATE_IDLE);

        assertFalse(mItemTouchHelperCallback.shouldBlockAction());
    }

    @Test
    public void onDropOverArchivalCard() {
        setupItemTouchHelperCallback(false);
        addArchivedMessageCard();

        AtomicInteger recordedTabId = new AtomicInteger(TabModel.INVALID_TAB_INDEX);

        mItemTouchHelperCallback.setOnDropOnArchivalMessageCardEventListener(recordedTabId::set);

        // Simulate the selection of card#1 in TabListModel.
        mItemTouchHelperCallback.setSelectedTabIndexForTesting(POSITION1);

        // Pretend a drag over the archived message card has started.
        mItemTouchHelperCallback.onChildDraw(
                mCanvas,
                mRecyclerView,
                mViewHolder1,
                4,
                8,
                ItemTouchHelper.ACTION_STATE_DRAG,
                true);

        assertEquals(
                AnimationStatus.HOVERED_CARD_ZOOM_IN,
                mModel.get(ARCHIVED_MSG_CARD_POSITION).model.get(CARD_ANIMATION_STATUS));

        mItemTouchHelperCallback.onSelectedChanged(null, ItemTouchHelper.ACTION_STATE_IDLE);
        assertEquals(
                AnimationStatus.HOVERED_CARD_ZOOM_OUT,
                mModel.get(ARCHIVED_MSG_CARD_POSITION).model.get(CARD_ANIMATION_STATUS));
        assertEquals(TAB1_ID, recordedTabId.get());
    }

    @Test
    public void onDropOverArchivalCard_noTabModelForCard_doesNotDrop() {
        setupItemTouchHelperCallback(false);
        addArchivedMessageCard();
        mCardTabModel = null;

        AtomicInteger recordedTabId = new AtomicInteger(TabModel.INVALID_TAB_INDEX);
        mItemTouchHelperCallback.setOnDropOnArchivalMessageCardEventListener(recordedTabId::set);
        mItemTouchHelperCallback.setSelectedTabIndexForTesting(POSITION1);

        mItemTouchHelperCallback.onChildDraw(
                mCanvas,
                mRecyclerView,
                mViewHolder1,
                4,
                8,
                ItemTouchHelper.ACTION_STATE_DRAG,
                true);

        assertEquals(
                AnimationStatus.CARD_RESTORE,
                mModel.get(ARCHIVED_MSG_CARD_POSITION).model.get(CARD_ANIMATION_STATUS));

        mItemTouchHelperCallback.onSelectedChanged(null, ItemTouchHelper.ACTION_STATE_IDLE);
        assertEquals(TabModel.INVALID_TAB_INDEX, recordedTabId.get());
    }

    @Test
    public void onDropOverArchivalCard_withoutHovering() {
        setupItemTouchHelperCallback(false);
        addArchivedMessageCard();

        AtomicInteger recordedTabId = new AtomicInteger(TabModel.INVALID_TAB_INDEX);

        mItemTouchHelperCallback.setOnDropOnArchivalMessageCardEventListener(recordedTabId::set);

        // Simulate the selection of card#1 in TabListModel.
        mItemTouchHelperCallback.setSelectedTabIndexForTesting(POSITION1);

        assertEquals(
                AnimationStatus.CARD_RESTORE,
                mModel.get(ARCHIVED_MSG_CARD_POSITION).model.get(CARD_ANIMATION_STATUS));

        mItemTouchHelperCallback.onSelectedChanged(null, ItemTouchHelper.ACTION_STATE_IDLE);
        assertEquals(
                AnimationStatus.CARD_RESTORE,
                mModel.get(ARCHIVED_MSG_CARD_POSITION).model.get(CARD_ANIMATION_STATUS));
        assertEquals(TabModel.INVALID_TAB_INDEX, recordedTabId.get());
    }

    @Test
    public void onHoverOverArchivalCard() {
        setupItemTouchHelperCallback(false);
        addArchivedMessageCard();

        // Simulate the selection of card#1 in TabListModel.
        mItemTouchHelperCallback.setSelectedTabIndexForTesting(POSITION1);

        // Pretend a drag over the archived message card has started.
        mItemTouchHelperCallback.onChildDraw(
                mCanvas,
                mRecyclerView,
                mViewHolder1,
                4,
                8,
                ItemTouchHelper.ACTION_STATE_DRAG,
                true);

        assertEquals(
                AnimationStatus.HOVERED_CARD_ZOOM_IN,
                mModel.get(ARCHIVED_MSG_CARD_POSITION).model.get(CARD_ANIMATION_STATUS));

        // Return to original position.
        mItemTouchHelperCallback.onChildDraw(
                mCanvas,
                mRecyclerView,
                mViewHolder1,
                0,
                0,
                ItemTouchHelper.ACTION_STATE_DRAG,
                true);
        assertEquals(
                AnimationStatus.HOVERED_CARD_ZOOM_OUT,
                mModel.get(ARCHIVED_MSG_CARD_POSITION).model.get(CARD_ANIMATION_STATUS));
    }

    @Test
    public void onHoverAndDropPinnedTabOverArchivalCard() {
        setupItemTouchHelperCallback(false);
        addArchivedMessageCard();
        mModel.get(POSITION1).model.set(IS_PINNED, true);

        AtomicInteger recordedTabId = new AtomicInteger(TabModel.INVALID_TAB_INDEX);

        mItemTouchHelperCallback.setOnDropOnArchivalMessageCardEventListener(recordedTabId::set);

        // Simulate the selection of card#1 in TabListModel.
        mItemTouchHelperCallback.setSelectedTabIndexForTesting(POSITION1);

        // Pretend a drag over the archived message card has started.
        mItemTouchHelperCallback.onChildDraw(
                mCanvas,
                mRecyclerView,
                mViewHolder1,
                4,
                8,
                ItemTouchHelper.ACTION_STATE_DRAG,
                true);
        assertEquals(
                AnimationStatus.CARD_RESTORE,
                mModel.get(ARCHIVED_MSG_CARD_POSITION).model.get(CARD_ANIMATION_STATUS));

        // Return to original position.
        mItemTouchHelperCallback.onChildDraw(
                mCanvas,
                mRecyclerView,
                mViewHolder1,
                0,
                0,
                ItemTouchHelper.ACTION_STATE_DRAG,
                true);
        assertEquals(
                AnimationStatus.CARD_RESTORE,
                mModel.get(ARCHIVED_MSG_CARD_POSITION).model.get(CARD_ANIMATION_STATUS));
    }

    @Test
    public void onHoverOverArchivalCard_sharedTabGroup() {
        when(mTabGroupColorViewProvider.hasCollaborationId()).thenReturn(true);
        when(mTab1.getTabGroupId()).thenReturn(TabGroupId.generateNew());
        mViewHolder1.model.set(
                TabProperties.TAB_GROUP_COLOR_VIEW_PROVIDER, mTabGroupColorViewProvider);

        setupItemTouchHelperCallback(false);
        addArchivedMessageCard();

        // Simulate the selection of card#1 in TabListModel.
        mItemTouchHelperCallback.setSelectedTabIndexForTesting(POSITION1);

        // Pretend a drag over the archived message card has started.
        mItemTouchHelperCallback.onChildDraw(
                mCanvas,
                mRecyclerView,
                mViewHolder1,
                4,
                8,
                ItemTouchHelper.ACTION_STATE_DRAG,
                true);

        assertEquals(
                AnimationStatus.CARD_RESTORE,
                mModel.get(ARCHIVED_MSG_CARD_POSITION).model.get(CARD_ANIMATION_STATUS));

        // Return to original position.
        mItemTouchHelperCallback.onChildDraw(
                mCanvas,
                mRecyclerView,
                mViewHolder1,
                0,
                0,
                ItemTouchHelper.ACTION_STATE_DRAG,
                true);
        assertEquals(
                AnimationStatus.CARD_RESTORE,
                mModel.get(ARCHIVED_MSG_CARD_POSITION).model.get(CARD_ANIMATION_STATUS));
    }

    @Test
    public void onTabMergeToGroup_willMergingCreateNewGroup() {
        Token groupId = Token.createRandom();
        doAnswer(
                        invocation -> {
                            when(mTab2.getTabGroupId())
                                    .thenReturn(TabGroupId.fromOptionalToken(groupId));
                            return null;
                        })
                .when(mTabModel)
                .mergeListOfTabsToGroup(any(), eq(mTab2), anyInt());

        // Simulate the selection of card#1 in TabListModel.
        mItemTouchHelperCallback.setSelectedTabIndexForTesting(POSITION1);

        // Simulate hovering on card#2.
        mItemTouchHelperCallback.setHoveredTabIndexForTesting(POSITION2);

        mItemTouchHelperCallback.onSelectedChanged(mViewHolder1, ItemTouchHelper.ACTION_STATE_IDLE);

        verify(mTabModel)
                .mergeListOfTabsToGroup(
                        List.of(mTab1),
                        mTab2,
                        TabGroupMergeNotificationType.NOTIFY_IF_NOT_NEW_GROUP);
        verify(mTabGroupCreationDialogManager).showDialog(groupId, mTabModel);
        assertEquals(1, mActionTester.getActionCount("TabGroup.Created.DropToMergeV2"));
        assertEquals(0, mActionTester.getActionCount("TabGrid.Drag.DropToMergeV2"));
    }

    @Test
    public void onTabMergeToGroup_noTabModelForCard_doesNotMerge() {
        mCardTabModel = null;
        mItemTouchHelperCallback.setSelectedTabIndexForTesting(POSITION1);
        mItemTouchHelperCallback.setHoveredTabIndexForTesting(POSITION2);

        mItemTouchHelperCallback.onSelectedChanged(mViewHolder1, ItemTouchHelper.ACTION_STATE_IDLE);

        verify(mTabModel, never()).mergeListOfTabsToGroup(any(), any(), anyInt());
        verify(mTabGroupCreationDialogManager, never()).showDialog(any(), any());
        verify(mGridLayoutManager, never()).removeView(mItemView1);
        assertEquals(0, mActionTester.getActionCount("TabGroup.Created.DropToMergeV2"));
        assertEquals(0, mActionTester.getActionCount("TabGrid.Drag.DropToMergeV2"));
    }

    @Test
    public void onTabMergeToGroup_mergeWithExistingGroup() {
        Token groupId = Token.createRandom();
        mModel.get(POSITION2).model.set(CARD_TYPE, ModelType.TAB_GROUP);
        mModel.get(POSITION2).model.set(TabProperties.TAB_GROUP_HEADER_ID, groupId);
        when(mTab2.getTabGroupId()).thenReturn(TabGroupId.fromOptionalToken(groupId));
        doReturn(List.of(mTab2))
                .when(mTabModel)
                .getTabsInGroup(TabGroupId.fromOptionalToken(groupId));

        // Simulate the selection of card#1 in TabListModel.
        mItemTouchHelperCallback.setSelectedTabIndexForTesting(POSITION1);

        // Simulate hovering on card#2.
        mItemTouchHelperCallback.setHoveredTabIndexForTesting(POSITION2);

        mItemTouchHelperCallback.onSelectedChanged(mViewHolder1, ItemTouchHelper.ACTION_STATE_IDLE);

        verify(mTabModel)
                .mergeListOfTabsToGroup(
                        List.of(mTab1),
                        mTab2,
                        TabGroupMergeNotificationType.NOTIFY_IF_NOT_NEW_GROUP);
        verify(mTabGroupCreationDialogManager, never()).showDialog(any(), any());
        assertEquals(0, mActionTester.getActionCount("TabGroup.Created.DropToMergeV2"));
        assertEquals(1, mActionTester.getActionCount("TabGrid.Drag.DropToMergeV2"));
    }

    @Test
    public void onTabMergeToGroup_mergeGroupOntoStandaloneTab() {
        Token groupId = Token.createRandom();
        mModel.get(POSITION1).model.set(CARD_TYPE, ModelType.TAB_GROUP);
        mModel.get(POSITION1).model.set(TabProperties.TAB_GROUP_HEADER_ID, groupId);
        when(mTab1.getTabGroupId()).thenReturn(TabGroupId.fromOptionalToken(groupId));
        when(mTab3.getTabGroupId()).thenReturn(TabGroupId.fromOptionalToken(groupId));
        doReturn(List.of(mTab1, mTab3))
                .when(mTabModel)
                .getTabsInGroup(TabGroupId.fromOptionalToken(groupId));

        mItemTouchHelperCallback.setSelectedTabIndexForTesting(POSITION1);
        mItemTouchHelperCallback.setHoveredTabIndexForTesting(POSITION2);

        mItemTouchHelperCallback.onSelectedChanged(mViewHolder1, ItemTouchHelper.ACTION_STATE_IDLE);

        verify(mTabModel)
                .mergeListOfTabsToGroup(
                        List.of(mTab1, mTab3),
                        mTab2,
                        TabGroupMergeNotificationType.NOTIFY_IF_NOT_NEW_GROUP);
        verify(mTabGroupCreationDialogManager, never()).showDialog(any(), any());
        assertEquals(0, mActionTester.getActionCount("TabGroup.Created.DropToMergeV2"));
        assertEquals(1, mActionTester.getActionCount("TabGrid.Drag.DropToMergeV2"));
    }

    @Test
    public void onReleaseTab_MergeGroupOntoTab_ListShifts_ResetsCardStates() {
        Token groupId = Token.createRandom();
        mModel.get(POSITION1).model.set(CARD_TYPE, ModelType.TAB_GROUP);
        mModel.get(POSITION1).model.set(TabProperties.TAB_GROUP_HEADER_ID, groupId);
        when(mTab1.getTabGroupId()).thenReturn(TabGroupId.fromOptionalToken(groupId));
        when(mTab3.getTabGroupId()).thenReturn(TabGroupId.fromOptionalToken(groupId));
        doReturn(List.of(mTab1, mTab3))
                .when(mTabModel)
                .getTabsInGroup(TabGroupId.fromOptionalToken(groupId));

        PropertyModel draggedModel = mModel.get(POSITION1).model;
        PropertyModel hoveredModel = mModel.get(POSITION2).model;
        PropertyModel neighborModel = mModel.get(POSITION3).model;
        draggedModel.set(CARD_ANIMATION_STATUS, AnimationStatus.SELECTED_CARD_ZOOM_IN);
        draggedModel.set(CARD_ALPHA, 0.8f);
        hoveredModel.set(CARD_ANIMATION_STATUS, AnimationStatus.HOVERED_CARD_ZOOM_IN);
        mItemTouchHelperCallback.setSelectedTabIndexForTesting(POSITION1);
        mItemTouchHelperCallback.setSelectedModelForTesting(draggedModel);
        mItemTouchHelperCallback.setHoveredTabIndexForTesting(POSITION2);

        // Like a data provider: the hovered tab card is removed and the dragged group survives.
        doAnswer(
                        invocation -> {
                            mModel.removeAt(POSITION2);
                            return null;
                        })
                .when(mTabModel)
                .mergeListOfTabsToGroup(any(), eq(mTab2), anyInt());

        mItemTouchHelperCallback.onSelectedChanged(mViewHolder1, ItemTouchHelper.ACTION_STATE_IDLE);

        assertEquals(
                AnimationStatus.HOVERED_CARD_ZOOM_OUT, hoveredModel.get(CARD_ANIMATION_STATUS));
        assertEquals(
                AnimationStatus.SELECTED_CARD_ZOOM_OUT, draggedModel.get(CARD_ANIMATION_STATUS));
        assertEquals(1f, draggedModel.get(CARD_ALPHA), 0f);
        assertEquals(AnimationStatus.CARD_RESTORE, neighborModel.get(CARD_ANIMATION_STATUS));
    }

    @Test
    public void orchestratorCreatedOnParityEnabled() {
        mItemTouchHelperCallback = spy(mItemTouchHelperCallback);
        mItemTouchHelperCallback.setOnLongPressTabItemEventListener((a, b) -> () -> {});
        verify(mItemTouchHelperCallback)
                .setTabGridItemLongPressOrchestrator(any(TabGridItemLongPressOrchestrator.class));
    }

    @Test(expected = AssertionError.class)
    public void orchestratorNotCreatedTwice() {
        mItemTouchHelperCallback = spy(mItemTouchHelperCallback);
        mItemTouchHelperCallback.setOnLongPressTabItemEventListener((a, b) -> () -> {});
        mItemTouchHelperCallback.setOnLongPressTabItemEventListener((a, b) -> () -> {});
        verify(mItemTouchHelperCallback)
                .setTabGridItemLongPressOrchestrator(any(TabGridItemLongPressOrchestrator.class));
    }

    @Test
    public void orchestratorTriggeredOnSelectedChanged() {
        mItemTouchHelperCallback.setTabGridItemLongPressOrchestrator(
                mTabGridItemLongPressOrchestrator);
        mItemTouchHelperCallback.onSelectedChanged(mViewHolder1, ItemTouchHelper.ACTION_STATE_IDLE);
        verify(mTabGridItemLongPressOrchestrator)
                .onSelectedChanged(
                        mViewHolder1.getBindingAdapterPosition(),
                        ItemTouchHelper.ACTION_STATE_IDLE);
    }

    @Test
    public void orchestratorTriggeredOnChildDraw() {
        mItemTouchHelperCallback.setTabGridItemLongPressOrchestrator(
                mTabGridItemLongPressOrchestrator);
        float displacement = 2.f;
        mItemTouchHelperCallback.onChildDraw(
                mCanvas,
                mRecyclerView,
                mViewHolder1,
                displacement,
                displacement,
                ItemTouchHelper.ACTION_STATE_IDLE,
                true);
        float displacementSquared = displacement * displacement;
        verify(mTabGridItemLongPressOrchestrator)
                .processChildDisplacement(displacementSquared + displacementSquared);
    }

    @Test
    public void orchestratorCancelledOnClearView() {
        mItemTouchHelperCallback.setTabGridItemLongPressOrchestrator(
                mTabGridItemLongPressOrchestrator);
        mItemTouchHelperCallback.setCurrentActionStateForTesting(ItemTouchHelper.ACTION_STATE_DRAG);
        mItemTouchHelperCallback.clearView(mRecyclerView, mViewHolder1);
        verify(mTabGridItemLongPressOrchestrator).cancel();
    }

    @Test
    public void getMovementFlags_mouseInput_disablesSwipe() {
        mItemTouchHelperCallback.setIsMouseInputSource(true);
        assertFalse(mItemTouchHelperCallback.hasSwipeFlagForTesting(mRecyclerView, mViewHolder1));
        assertTrue(mItemTouchHelperCallback.hasDragFlagForTesting(mRecyclerView, mViewHolder1));
    }

    @Test
    public void interpolateOutOfBoundsScroll_mouseInput_returnsZero() {
        mItemTouchHelperCallback.setIsMouseInputSource(true);
        assertEquals(
                0,
                mItemTouchHelperCallback.interpolateOutOfBoundsScroll(
                        mRecyclerView, 100, 10, 1000, 100));
    }

    @Test
    public void testOnMove_PinnedTab_WithinPinnedTabs() {
        // Setup: 2 pinned tabs and 2 unpinned tabs.
        when(mTab1.getIsPinned()).thenReturn(true);
        when(mTab2.getIsPinned()).thenReturn(true);
        when(mTab3.getIsPinned()).thenReturn(false);
        when(mTabModel.indexOf(mTab1)).thenReturn(0);
        when(mTabModel.indexOf(mTab2)).thenReturn(1);
        when(mTabModel.findFirstNonPinnedTabIndex()).thenReturn(2);

        // Drag pinned tab1 to pinned tab2's position.
        mItemTouchHelperCallback.onMove(mRecyclerView, mViewHolder1, mViewHolder2);
        // Verify that tab1 is moved to index 1.
        verify(mTabModel).moveTab(TAB1_ID, 1);
    }

    @Test
    public void testOnMove_UnpinnedTab_WithinUnpinnedTabs() {
        // Setup: 2 pinned tabs and 2 unpinned tabs.
        when(mTab1.getIsPinned()).thenReturn(true);
        when(mTab2.getIsPinned()).thenReturn(true);
        when(mTab3.getIsPinned()).thenReturn(false);
        when(mTabModel.indexOf(mTab1)).thenReturn(0);
        when(mTabModel.indexOf(mTab2)).thenReturn(1);
        when(mTabModel.indexOf(mTab3)).thenReturn(2);
        when(mTabModel.indexOf(mTab4)).thenReturn(3);
        when(mTabModel.findFirstNonPinnedTabIndex()).thenReturn(2);

        // Drag unpinned tab3 to unpinned tab4's position.
        mItemTouchHelperCallback.onMove(mRecyclerView, mViewHolder3, mViewHolder4);

        // Verify that tab3 is moved to index 3.
        verify(mTabModel).moveTab(TAB3_ID, 3);
    }

    @Test
    public void testOnMove_UsesCardTabModel() {
        TabModel cardTabModel = mock(TabModel.class);
        mCardTabModel = cardTabModel;

        assertTrue(mItemTouchHelperCallback.onMove(mRecyclerView, mViewHolder3, mViewHolder4));

        verify(cardTabModel).moveTab(eq(TAB3_ID), anyInt());
        verify(mTabModel, never()).moveTab(anyInt(), anyInt());
    }

    @Test
    public void testOnMove_NoTabModelForCard_DoesNotMove() {
        mCardTabModel = null;

        assertFalse(mItemTouchHelperCallback.onMove(mRecyclerView, mViewHolder3, mViewHolder4));

        verify(mTabModel, never()).moveTab(anyInt(), anyInt());
        verify(mTabModel, never()).moveGroupToIndex(any(), anyInt());
    }

    @Test
    public void testOnMove_GroupedTab_pinnedTabTriedToMoveBeyondLimit() {
        // Setup: 2 pinned tabs, 2 grouped tabs.
        when(mTab1.getIsPinned()).thenReturn(true);
        when(mTab2.getIsPinned()).thenReturn(true);
        when(mTab3.getIsPinned()).thenReturn(false);
        when(mTab4.getIsPinned()).thenReturn(false);
        TabGroupId groupId = TabGroupId.generateNew();
        when(mTab3.getTabGroupId()).thenReturn(groupId);
        when(mTab4.getTabGroupId()).thenReturn(groupId);

        when(mTabModel.getTabsInGroup(groupId)).thenReturn(List.of(mTab3, mTab4));

        when(mTabModel.indexOf(mTab1)).thenReturn(0);
        when(mTabModel.indexOf(mTab2)).thenReturn(1);
        when(mTabModel.indexOf(mTab3)).thenReturn(2);
        when(mTabModel.indexOf(mTab4)).thenReturn(3);
        when(mTabModel.findFirstNonPinnedTabIndex()).thenReturn(2);

        // Try drag a pinned tab to an unpinned tab's position.
        mItemTouchHelperCallback.onMove(mRecyclerView, mViewHolder1, mViewHolder4);

        // Verify that the tab is moved to index 1, the last possible position for a pinned tab.
        verify(mTabModel).moveTab(TAB1_ID, 1);
    }

    @Test
    public void testOnMove_GroupedTab_unpinnedTabTriedToMoveIntoPinnedArea() {
        // Setup: 2 pinned tabs, 2 grouped tabs.
        when(mTab1.getIsPinned()).thenReturn(true);
        when(mTab2.getIsPinned()).thenReturn(true);
        when(mTab3.getIsPinned()).thenReturn(false);
        when(mTab4.getIsPinned()).thenReturn(false);
        TabGroupId groupId = TabGroupId.generateNew();
        when(mTab3.getTabGroupId()).thenReturn(groupId);
        when(mTabModel.indexOf(mTab1)).thenReturn(0);
        when(mTabModel.indexOf(mTab2)).thenReturn(1);
        when(mTabModel.indexOf(mTab3)).thenReturn(2);
        when(mTabModel.indexOf(mTab4)).thenReturn(3);
        when(mTabModel.findFirstNonPinnedTabIndex()).thenReturn(2);

        // Try drag an unpinned tab to a pinned tab's position.
        mItemTouchHelperCallback.onMove(mRecyclerView, mViewHolder3, mViewHolder1);

        // Verify that the tab is moved to index 2, the first possible position for an unpinned
        // tab.
        verify(mTabModel).moveGroupToIndex(groupId, 2);
    }

    @Test
    public void testOnMove_AllUnpinnedTabs_MovedAround() {
        // Setup: all tabs are unpinned.
        when(mTab1.getIsPinned()).thenReturn(false);
        when(mTab2.getIsPinned()).thenReturn(false);
        when(mTab3.getIsPinned()).thenReturn(false);
        when(mTabModel.indexOf(mTab1)).thenReturn(0);
        when(mTabModel.indexOf(mTab4)).thenReturn(3);
        when(mTabModel.findFirstNonPinnedTabIndex()).thenReturn(0);

        // Drag tab1 to tab4's position.
        mItemTouchHelperCallback.onMove(mRecyclerView, mViewHolder1, mViewHolder4);

        // Verify that tab1 is moved to index 3.
        verify(mTabModel).moveTab(TAB1_ID, 3);
    }

    @Test
    public void testOnMove_AllPinnedTabs_MovedAround() {
        // Setup: all tabs are pinned.
        when(mTab1.getIsPinned()).thenReturn(true);
        when(mTab2.getIsPinned()).thenReturn(true);
        when(mTab3.getIsPinned()).thenReturn(true);
        when(mTabModel.indexOf(mTab1)).thenReturn(0);
        when(mTabModel.indexOf(mTab4)).thenReturn(3);
        // All tabs are pinned, so the first non-pinned tab is at the end of the list.
        when(mTabModel.findFirstNonPinnedTabIndex()).thenReturn(4);

        // Drag tab1 to tab4's position.
        mItemTouchHelperCallback.onMove(mRecyclerView, mViewHolder1, mViewHolder4);

        // Verify that tab1 is moved to index 3.
        verify(mTabModel).moveTab(TAB1_ID, 3);
    }

    @Test
    public void canDropOver_pinnedAndUnpinned() {
        setupItemTouchHelperCallback(false);

        // A pinned tab cannot be dropped on an unpinned tab.
        mViewHolder1.model.set(IS_PINNED, true);
        mViewHolder2.model.set(IS_PINNED, false);
        assertFalse(
                mItemTouchHelperCallback.canDropOver(mRecyclerView, mViewHolder1, mViewHolder2));

        // An unpinned tab cannot be dropped on a pinned tab.
        assertFalse(
                mItemTouchHelperCallback.canDropOver(mRecyclerView, mViewHolder2, mViewHolder1));

        // A pinned tab can be dropped on another pinned tab.
        mViewHolder2.model.set(IS_PINNED, true);
        assertTrue(mItemTouchHelperCallback.canDropOver(mRecyclerView, mViewHolder1, mViewHolder2));

        // An unpinned tab can be dropped on another unpinned tab.
        mViewHolder1.model.set(IS_PINNED, false);
        mViewHolder2.model.set(IS_PINNED, false);
        assertTrue(mItemTouchHelperCallback.canDropOver(mRecyclerView, mViewHolder1, mViewHolder2));
    }

    @Test
    public void onDragTab_Hovered_pinnedTab() {
        // Setup: tab1 is pinned, tab2 is not.
        mViewHolder1.model.set(IS_PINNED, true);
        mViewHolder2.model.set(IS_PINNED, false);

        // Drag pinned card#1 rightwards to hover on unpinned card#2.
        verifyDrag(mViewHolder1, 5, 0, POSITION2, AnimationStatus.CARD_RESTORE);

        // Drag unpinned card#2 leftwards to hover on pinned card#1.
        verifyDrag(mViewHolder2, -5, 0, POSITION1, AnimationStatus.CARD_RESTORE);

        // Setup: tab1 and tab2 are pinned.
        mViewHolder1.model.set(IS_PINNED, true);
        mViewHolder2.model.set(IS_PINNED, true);

        // Drag pinned card#1 rightwards to hover on pinned card#2.
        verifyDrag(mViewHolder1, 5, 0, POSITION2, AnimationStatus.CARD_RESTORE);
    }

    @Test
    public void testClearCardState() {
        mItemTouchHelperCallback.onSelectedChanged(mViewHolder1, ItemTouchHelper.ACTION_STATE_DRAG);
        assertThat(
                mModel.get(POSITION1).model.get(CardProperties.CARD_ANIMATION_STATUS),
                equalTo(AnimationStatus.SELECTED_CARD_ZOOM_IN));
        assertThat(mModel.get(POSITION1).model.get(CARD_ALPHA), equalTo(0.8f));

        mItemTouchHelperCallback.setHoveredTabIndexForTesting(POSITION2);
        mModel.updateHoveredCardForHover(POSITION2, true);
        assertThat(
                mModel.get(POSITION2).model.get(CardProperties.CARD_ANIMATION_STATUS),
                equalTo(AnimationStatus.HOVERED_CARD_ZOOM_IN));

        mItemTouchHelperCallback.clearCardState();

        assertThat(
                mModel.get(POSITION1).model.get(CardProperties.CARD_ANIMATION_STATUS),
                equalTo(AnimationStatus.SELECTED_CARD_ZOOM_OUT));
        assertThat(mModel.get(POSITION1).model.get(CARD_ALPHA), equalTo(1f));
        assertThat(
                mModel.get(POSITION2).model.get(CardProperties.CARD_ANIMATION_STATUS),
                equalTo(AnimationStatus.HOVERED_CARD_ZOOM_OUT));
    }

    @Test
    public void testClearCardState_ArchivedMessage() {
        setupItemTouchHelperCallback(false);
        addArchivedMessageCard();

        mItemTouchHelperCallback.setSelectedTabIndexForTesting(POSITION1);

        // Pretend a drag over the archived message card has started.
        mItemTouchHelperCallback.onChildDraw(
                mCanvas,
                mRecyclerView,
                mViewHolder1,
                4,
                8,
                ItemTouchHelper.ACTION_STATE_DRAG,
                true);

        assertEquals(
                AnimationStatus.HOVERED_CARD_ZOOM_IN,
                mModel.get(ARCHIVED_MSG_CARD_POSITION).model.get(CARD_ANIMATION_STATUS));

        mItemTouchHelperCallback.clearCardState();

        assertEquals(
                AnimationStatus.HOVERED_CARD_ZOOM_OUT,
                mModel.get(ARCHIVED_MSG_CARD_POSITION).model.get(CARD_ANIMATION_STATUS));
    }

    private void verifyDrag(
            RecyclerView.ViewHolder viewHolder, float dX, float dY, int targetIndex, int status) {
        // Simulate the process of dragging one card to a position.
        mItemTouchHelperCallback.onChildDraw(
                mCanvas,
                mRecyclerView,
                viewHolder,
                dX,
                dY,
                ItemTouchHelper.ACTION_STATE_DRAG,
                true);

        // Verify the card in target index is in correct status.
        assertThat(
                mModel.get(targetIndex).model.get(CardProperties.CARD_ANIMATION_STATUS),
                equalTo(status));
    }

    private void initAndAssertAllProperties() {
        for (int i = 0; i < mTabModel.getCount(); i++) {
            Tab tab = mTabModel.getTabAt(i);
            addTabInfoModel(tab);
        }

        assertThat(mModel.size(), equalTo(4));

        assertThat(mModel.get(0).model.get(TabProperties.TAB_ID), equalTo(TAB1_ID));
        assertThat(mModel.get(1).model.get(TabProperties.TAB_ID), equalTo(TAB2_ID));
        assertThat(mModel.get(2).model.get(TabProperties.TAB_ID), equalTo(TAB3_ID));
        assertThat(mModel.get(3).model.get(TabProperties.TAB_ID), equalTo(TAB4_ID));

        assertThat(
                mModel.get(0).model.get(CardProperties.CARD_ANIMATION_STATUS),
                equalTo(AnimationStatus.CARD_RESTORE));
        assertThat(
                mModel.get(1).model.get(CardProperties.CARD_ANIMATION_STATUS),
                equalTo(AnimationStatus.CARD_RESTORE));
        assertThat(
                mModel.get(2).model.get(CardProperties.CARD_ANIMATION_STATUS),
                equalTo(AnimationStatus.CARD_RESTORE));
        assertThat(
                mModel.get(3).model.get(CardProperties.CARD_ANIMATION_STATUS),
                equalTo(AnimationStatus.CARD_RESTORE));

        assertThat(mModel.get(0).model.get(CARD_ALPHA), equalTo(1f));
        assertThat(mModel.get(1).model.get(CARD_ALPHA), equalTo(1f));
        assertThat(mModel.get(2).model.get(CARD_ALPHA), equalTo(1f));
        assertThat(mModel.get(3).model.get(CARD_ALPHA), equalTo(1f));
    }

    private void addTabInfoModel(Tab tab) {
        PropertyModel tabInfo =
                new PropertyModel.Builder(TabProperties.ALL_KEYS_TAB_GRID)
                        .with(TabProperties.TAB_ID, tab.getId())
                        .with(TabProperties.TAB_GROUP_COLOR_VIEW_PROVIDER, null)
                        .with(CardProperties.CARD_ANIMATION_STATUS, AnimationStatus.CARD_RESTORE)
                        .with(CARD_ALPHA, 1f)
                        .with(CARD_TYPE, TAB)
                        .build();
        mModel.add(new ListItem(UiType.TAB, tabInfo));
    }

    private void addArchivedMessageCard() {
        PropertyModel model =
                new PropertyModel.Builder(ArchivedTabsCardViewProperties.ALL_KEYS)
                        .with(MESSAGE_TYPE, MessageType.ARCHIVED_TABS_MESSAGE)
                        .with(CARD_TYPE, ModelType.MESSAGE)
                        .build();
        mModel.add(new ListItem(UiType.ARCHIVED_TABS_MESSAGE, model));
        mGridLayoutManager.setItemBounds(ARCHIVED_MSG_CARD_POSITION, new Rect(0, 10, 9, 12));
        layoutRecyclerView();

        assertFalse(mModel.get(ARCHIVED_MSG_CARD_POSITION).model.containsKey(TabProperties.TAB_ID));
        assertThat(
                mModel.get(ARCHIVED_MSG_CARD_POSITION)
                        .model
                        .get(CardProperties.CARD_ANIMATION_STATUS),
                equalTo(AnimationStatus.CARD_RESTORE));
    }

    private Tab prepareTab(int id, String title) {
        Tab tab = mock(Tab.class);
        doReturn(id).when(tab).getId();
        doReturn(title).when(tab).getTitle();
        return tab;
    }

    private ViewHolder createViewHolder(@UiType int uiType) {
        PropertyModel model =
                new PropertyModel.Builder(MessageCardViewProperties.ALL_KEYS)
                        .with(CARD_TYPE, ModelType.MESSAGE)
                        .build();
        return createViewHolder(uiType, model);
    }

    private ViewHolder createViewHolder(@UiType int uiType, PropertyModel model) {
        ViewHolder viewHolder = mSimpleAdapter.createViewHolder(mRecyclerView, uiType);
        viewHolder.model = model;
        return viewHolder;
    }

    @Test
    public void testBeforeOnItemTouchListener_SetsMouseInputSource() {
        OnItemTouchListener listener =
                TabListItemTouchHelperCallback.createBeforeOnItemTouchListener(
                        mItemTouchHelperCallback);

        // Test mouse input source.
        MotionEvent mouseEvent = mock(MotionEvent.class);
        when(mouseEvent.getSource()).thenReturn(InputDevice.SOURCE_MOUSE);

        assertFalse(listener.onInterceptTouchEvent(mRecyclerView, mouseEvent));
        // Verify that the callback has mIsMouseInputSource set to true.
        // We can verify this via getMovementFlags() which disables swiping for mouse.
        mItemTouchHelperCallback.getMovementFlags(mRecyclerView, mViewHolder1);
        assertFalse(mItemTouchHelperCallback.hasSwipeFlagForTesting(mRecyclerView, mViewHolder1));

        // Test touch screen input source.
        MotionEvent touchEvent = mock(MotionEvent.class);
        when(touchEvent.getSource()).thenReturn(InputDevice.SOURCE_TOUCHSCREEN);

        assertFalse(listener.onInterceptTouchEvent(mRecyclerView, touchEvent));
        // Verify that the callback has mIsMouseInputSource set to false.
        // Swipe flag should be enabled now.
        mItemTouchHelperCallback.getMovementFlags(mRecyclerView, mViewHolder1);
        assertTrue(mItemTouchHelperCallback.hasSwipeFlagForTesting(mRecyclerView, mViewHolder1));
    }

    @Test
    public void testAfterOnItemTouchListener_BlocksUpEventWhenRequested() {
        OnItemTouchListener listener =
                TabListItemTouchHelperCallback.createAfterOnItemTouchListener(
                        mItemTouchHelperCallback);

        // Enable touch block.
        mItemTouchHelperCallback.setShouldBlockActionForTesting(true);

        // Test ACTION_UP is intercepted/blocked.
        MotionEvent upEvent = mock(MotionEvent.class);
        when(upEvent.getActionMasked()).thenReturn(MotionEvent.ACTION_UP);

        assertTrue(listener.onInterceptTouchEvent(mRecyclerView, upEvent));

        // The block bit is consumed single-use, so subsequent actions should not be blocked.
        MotionEvent upEvent2 = mock(MotionEvent.class);
        when(upEvent2.getActionMasked()).thenReturn(MotionEvent.ACTION_UP);

        assertFalse(listener.onInterceptTouchEvent(mRecyclerView, upEvent2));

        // Test ACTION_DOWN is NOT blocked even if block is enabled.
        mItemTouchHelperCallback.setShouldBlockActionForTesting(true);
        MotionEvent downEvent = mock(MotionEvent.class);
        when(downEvent.getActionMasked()).thenReturn(MotionEvent.ACTION_DOWN);

        assertFalse(listener.onInterceptTouchEvent(mRecyclerView, downEvent));
    }

    @Test
    public void getSwipeThreshold_delegatesToSwipeHandlerUsingParentWidth() {
        setupItemTouchHelperCallback(/* isDialog= */ false);

        assertEquals(
                THRESHOLD / mRecyclerView.getWidth(),
                mItemTouchHelperCallback.getSwipeThreshold(mViewHolder1),
                0.001f);

        RecyclerView.ViewHolder unattachedViewHolder =
                new RecyclerView.ViewHolder(new View(ContextUtils.getApplicationContext())) {};
        assertEquals(
                0.5f, mItemTouchHelperCallback.getSwipeThreshold(unattachedViewHolder), 0.001f);
    }
}
