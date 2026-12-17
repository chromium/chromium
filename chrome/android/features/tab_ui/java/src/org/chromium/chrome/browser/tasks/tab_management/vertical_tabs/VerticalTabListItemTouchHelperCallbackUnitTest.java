// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tasks.tab_management.vertical_tabs;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import android.app.Activity;
import android.content.Context;
import android.graphics.Canvas;
import android.graphics.Rect;
import android.view.InputDevice;
import android.view.MotionEvent;
import android.view.View;
import android.view.ViewConfiguration;
import android.view.ViewGroup;
import android.widget.FrameLayout;

import androidx.recyclerview.widget.GridLayoutManager;
import androidx.recyclerview.widget.ItemTouchHelper;
import androidx.recyclerview.widget.LinearLayoutManager;
import androidx.recyclerview.widget.RecyclerView;
import androidx.test.core.app.ApplicationProvider;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.Mockito;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.Robolectric;
import org.robolectric.annotation.Config;
import org.robolectric.shadows.ShadowSystemClock;

import org.chromium.base.Callback;
import org.chromium.base.Token;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.RobolectricUtil;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabSelectionType;
import org.chromium.chrome.browser.tab_ui.undo_tab_close_snackbar.UndoBarThrottle;
import org.chromium.chrome.browser.tabmodel.TabGroupMergeNotificationType;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.tabmodel.TabUngrouper;
import org.chromium.chrome.browser.tasks.tab_management.TabGridItemLongPressOrchestrator;
import org.chromium.chrome.browser.tasks.tab_management.TabListModel;
import org.chromium.chrome.browser.tasks.tab_management.TabProperties;
import org.chromium.chrome.browser.tasks.tab_management.TabProperties.UiType;
import org.chromium.chrome.browser.tasks.tab_management.data_provider.TabListDataProvider;
import org.chromium.chrome.tab_ui.R;
import org.chromium.components.split_tabs.SplitTabId;
import org.chromium.components.tab_groups.TabGroupId;
import org.chromium.ui.modelutil.MVCListAdapter.ListItem;
import org.chromium.ui.modelutil.PropertyModel;
import org.chromium.ui.modelutil.SimpleRecyclerViewAdapter;
import org.chromium.ui.recyclerview.widget.ItemTouchHelper2;

import java.time.Duration;
import java.util.ArrayList;
import java.util.Collections;
import java.util.IdentityHashMap;
import java.util.List;
import java.util.Set;
import java.util.function.Supplier;

/** Unit tests for {@link VerticalTabListItemTouchHelperCallback}. */
@RunWith(BaseRobolectricTestRunner.class)
@Config(qualifiers = "h1000dp")
public class VerticalTabListItemTouchHelperCallbackUnitTest {
    private static class TestRecyclerViewAdapter
            extends RecyclerView.Adapter<RecyclerView.ViewHolder> {
        private final List<RecyclerView.ViewHolder> mHolders = new ArrayList<>();
        private final IdentityHashMap<RecyclerView.ViewHolder, Integer> mExplicitItemViewTypes =
                new IdentityHashMap<>();
        private final Set<RecyclerView.ViewHolder> mFillerHolders =
                Collections.newSetFromMap(new IdentityHashMap<>());
        private RecyclerView.ViewHolder mPendingHolderToCreate;
        private int mCreateIndex;

        @Override
        public int getItemViewType(int position) {
            RecyclerView.ViewHolder holder = mHolders.get(position);
            if (mFillerHolders.contains(holder)) {
                return UiType.PRICE_MESSAGE;
            }
            Integer explicitType = mExplicitItemViewTypes.get(holder);
            if (explicitType != null) {
                return explicitType;
            }
            int type = holder.getItemViewType();
            return type != RecyclerView.INVALID_TYPE ? type : UiType.TAB;
        }

        @Override
        public RecyclerView.ViewHolder onCreateViewHolder(ViewGroup parent, int viewType) {
            if (mPendingHolderToCreate != null) {
                RecyclerView.ViewHolder holder = mPendingHolderToCreate;
                mPendingHolderToCreate = null;
                return holder;
            }
            return mHolders.get(mCreateIndex++);
        }

        @Override
        public void onBindViewHolder(RecyclerView.ViewHolder holder, int position) {}

        @Override
        public int getItemCount() {
            return mHolders.size();
        }

        void setHolders(RecyclerView recyclerView, RecyclerView.ViewHolder... holders) {
            mHolders.clear();
            mFillerHolders.clear();
            Collections.addAll(mHolders, holders);
            syncRecyclerView(recyclerView);
        }

        void assignViewType(
                RecyclerView recyclerView, RecyclerView.ViewHolder holder, @UiType int viewType) {
            mExplicitItemViewTypes.put(holder, viewType);
            if (holder.getItemViewType() == viewType) {
                return;
            }
            if (mHolders.contains(holder)) {
                syncRecyclerView(recyclerView);
                return;
            }
            ViewGroup parentGroup = holder.itemView.getParent() instanceof ViewGroup vg ? vg : null;
            int indexInParent = -1;
            ViewGroup.LayoutParams lp = holder.itemView.getLayoutParams();
            if (parentGroup != null) {
                indexInParent = parentGroup.indexOfChild(holder.itemView);
                parentGroup.removeView(holder.itemView);
            }
            mPendingHolderToCreate = holder;
            assertEquals(holder, createViewHolder(recyclerView, viewType));
            if (parentGroup != null) {
                parentGroup.addView(holder.itemView, indexInParent, lp);
            }
        }

        void setPosition(RecyclerView recyclerView, RecyclerView.ViewHolder holder, int position) {
            if (position < 0) {
                int existingIndex = mHolders.indexOf(holder);
                if (existingIndex != -1) {
                    mHolders.set(existingIndex, createFillerViewHolder(recyclerView.getContext()));
                    trimTrailingFillers();
                    syncRecyclerView(recyclerView);
                } else if (holder.getBindingAdapterPosition() != RecyclerView.NO_POSITION) {
                    syncRecyclerView(recyclerView);
                }
                return;
            }
            if (position < mHolders.size()
                    && mHolders.get(position) == holder
                    && holder.getBindingAdapterPosition() == position) {
                return;
            }
            int existingIndex = mHolders.indexOf(holder);
            if (existingIndex != -1 && existingIndex != position) {
                mHolders.set(existingIndex, createFillerViewHolder(recyclerView.getContext()));
            }
            while (mHolders.size() <= position) {
                mHolders.add(createFillerViewHolder(recyclerView.getContext()));
            }
            RecyclerView.ViewHolder displaced = mHolders.set(position, holder);
            if (displaced != null) {
                mFillerHolders.remove(displaced);
            }
            trimTrailingFillers();
            syncRecyclerView(recyclerView);
        }

        private RecyclerView.ViewHolder createFillerViewHolder(Context context) {
            View fillerView = new View(context);
            fillerView.setLayoutParams(new RecyclerView.LayoutParams(200, 20));
            RecyclerView.ViewHolder filler = new RecyclerView.ViewHolder(fillerView) {};
            mFillerHolders.add(filler);
            return filler;
        }

        private void trimTrailingFillers() {
            while (!mHolders.isEmpty()
                    && mFillerHolders.contains(mHolders.get(mHolders.size() - 1))) {
                mFillerHolders.remove(mHolders.remove(mHolders.size() - 1));
            }
        }

        private void syncRecyclerView(RecyclerView recyclerView) {
            IdentityHashMap<RecyclerView.ViewHolder, Rect> savedBounds = new IdentityHashMap<>();
            for (RecyclerView.ViewHolder holder : mHolders) {
                View v = holder.itemView;
                Rect bounds = new Rect(v.getLeft(), v.getTop(), v.getRight(), v.getBottom());
                if (!bounds.isEmpty()) {
                    savedBounds.put(holder, bounds);
                }
            }
            recyclerView.setAdapter(this);
            recyclerView.getRecycledViewPool().clear();
            for (RecyclerView.ViewHolder holder : mHolders) {
                if (holder.itemView.getParent() instanceof ViewGroup parentGroup) {
                    parentGroup.removeView(holder.itemView);
                }
                if (holder.itemView.getLayoutParams() == null) {
                    holder.itemView.setLayoutParams(new RecyclerView.LayoutParams(100, 50));
                }
            }
            mCreateIndex = 0;
            RobolectricUtil.runAllBackgroundAndUi();
            if (recyclerView.isLayoutRequested()) {
                int width = recyclerView.getWidth() > 0 ? recyclerView.getWidth() : 200;
                int height = recyclerView.getHeight() > 0 ? recyclerView.getHeight() : 1000;
                RobolectricUtil.measureAndLayout(recyclerView, width, height);
            }
            for (RecyclerView.ViewHolder holder : mHolders) {
                Rect bounds = savedBounds.get(holder);
                if (bounds != null) {
                    holder.itemView.layout(bounds.left, bounds.top, bounds.right, bounds.bottom);
                }
            }
        }
    }

    private static final int THROTTLE_TOKEN = 123;

    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    // TODO(crbug.com/562590772): Remove once all surfaces use TabListDataProvider.
    @Mock private Supplier<TabModel> mCurrentTabModelSupplier;
    @Mock private TabModel mTabModel;
    @Mock private TabUngrouper mTabUngrouper;
    @Mock private ItemTouchHelper2 mItemTouchHelper;

    @Mock
    private TabGridItemLongPressOrchestrator.OnLongPressTabItemEventListener mOnLongPressListener;

    @Mock private TabGridItemLongPressOrchestrator mOrchestrator;
    @Mock private VerticalTabListItemTouchHelperCallback.OnDragOutListener mOnDragOutListener;
    @Mock private Callback<Boolean> mDragStateChangedCallback;
    @Mock private UndoBarThrottle mUndoBarThrottle;
    @Mock private TabListDataProvider mDataProvider;
    @Mock private Canvas mCanvas;
    @Mock private Tab mTab1;
    @Mock private Tab mTab2;
    @Mock private Tab mTab3;

    private RecyclerView mRecyclerView;
    private FrameLayout mItemView;
    private View mChildView;
    private View mChildView2;
    private View mHeaderView;
    private View mActionButton;

    private TabListModel mModel;
    private SimpleRecyclerViewAdapter.ViewHolder mViewHolder;
    private SimpleRecyclerViewAdapter.ViewHolder mTargetViewHolder;
    private RecyclerView.ViewHolder mNonTabViewHolder;

    private VerticalTabListItemTouchHelperCallback mCallback;
    private PropertyModel mPropertyModel;
    private PropertyModel mTargetPropertyModel;

    private Context mContext;
    private TestRecyclerViewAdapter mAdapter;

    @Before
    public void setUp() {
        Activity activity = Robolectric.buildActivity(Activity.class).setup().get();
        mContext = activity;

        // TODO(crbug.com/562590772): Remove once all surfaces use TabListDataProvider.
        when(mCurrentTabModelSupplier.get()).thenReturn(mTabModel);
        when(mTabModel.getTabUngrouper()).thenReturn(mTabUngrouper);

        mItemView = new FrameLayout(mContext);
        mItemView.setLayoutParams(new RecyclerView.LayoutParams(200, 200));
        View targetItemView = new View(mContext);
        targetItemView.setLayoutParams(new RecyclerView.LayoutParams(200, 100));
        mChildView = new View(mContext);
        mChildView2 = new View(mContext);
        mHeaderView = new View(mContext);
        mActionButton = new View(mContext);

        mAdapter = new TestRecyclerViewAdapter();
        mRecyclerView = new RecyclerView(mContext);
        mRecyclerView.setLayoutManager(new LinearLayoutManager(mContext));
        mRecyclerView.setAdapter(mAdapter);
        mRecyclerView.setItemAnimator(null);
        FrameLayout container = new FrameLayout(mContext);
        container.addView(
                mRecyclerView,
                new FrameLayout.LayoutParams(
                        ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT));
        activity.setContentView(container, new ViewGroup.LayoutParams(200, 1000));

        mNonTabViewHolder = new RecyclerView.ViewHolder(new View(mContext)) {};

        // Set up the mocked property model for the dragged view holder.
        mPropertyModel =
                new PropertyModel.Builder(TabProperties.ALL_KEYS_TAB_GRID)
                        .with(
                                TabListModel.CardProperties.CARD_TYPE,
                                TabListModel.CardProperties.ModelType.TAB)
                        .with(TabProperties.TAB_ID, 1)
                        .build();

        mViewHolder = new SimpleRecyclerViewAdapter.ViewHolder(mItemView, /* binder= */ null);
        mViewHolder.model = mPropertyModel;

        // Set up the mocked property model for the target drop view holder.
        mTargetPropertyModel =
                new PropertyModel.Builder(TabProperties.ALL_KEYS_TAB_GRID)
                        .with(
                                TabListModel.CardProperties.CARD_TYPE,
                                TabListModel.CardProperties.ModelType.TAB)
                        .with(TabProperties.TAB_ID, 2)
                        .build();
        mTargetViewHolder =
                new SimpleRecyclerViewAdapter.ViewHolder(targetItemView, /* binder= */ null);
        mTargetViewHolder.model = mTargetPropertyModel;

        mModel = new TabListModel();
        mModel.add(new ListItem(TabProperties.UiType.TAB, mPropertyModel));
        mModel.add(new ListItem(TabProperties.UiType.TAB, mTargetPropertyModel));

        mCallback = createCallback(/* dataProvider= */ null);
        mockRecyclerViewChildren(mViewHolder, mTargetViewHolder);
        setBindingAdapterPosition(mViewHolder, 0);
        setBindingAdapterPosition(mTargetViewHolder, 1);
    }

    private VerticalTabListItemTouchHelperCallback createCallback(
            @Nullable TabListDataProvider dataProvider) {
        VerticalTabListItemTouchHelperCallback callback =
                new VerticalTabListItemTouchHelperCallback(
                        mContext, mModel, mCurrentTabModelSupplier, mUndoBarThrottle, dataProvider);
        callback.setRecyclerView(mRecyclerView);
        return callback;
    }

    @Test
    public void testGetMovementFlags_RegularTab() {
        // Regular tabs can only move UP or DOWN.
        mPropertyModel.set(TabProperties.IS_PINNED, false);

        int flags = mCallback.getMovementFlags(mRecyclerView, mViewHolder);
        int dragFlags =
                ItemTouchHelper.UP
                        | ItemTouchHelper.DOWN
                        | ItemTouchHelper.LEFT
                        | ItemTouchHelper.RIGHT;
        assertEquals(ItemTouchHelper2.Callback.makeMovementFlags(dragFlags, 0), flags);
    }

    @Test
    public void testGetMovementFlags_PinnedTab() {
        setItemViewType(mViewHolder, TabProperties.UiType.PINNED_TAB);

        // Pinned tab placeholders in the main vertical list (LinearLayoutManager) return 0.
        mRecyclerView.setLayoutManager(new LinearLayoutManager(mContext));
        assertEquals(0, mCallback.getMovementFlags(mRecyclerView, mViewHolder));

        // Pinned tab cards in the top strip (GridLayoutManager) return movement flags.
        mRecyclerView.setLayoutManager(new GridLayoutManager(mContext, /* spanCount= */ 2));
        int flags = mCallback.getMovementFlags(mRecyclerView, mViewHolder);
        int dragFlags =
                ItemTouchHelper.UP
                        | ItemTouchHelper.DOWN
                        | ItemTouchHelper.LEFT
                        | ItemTouchHelper.RIGHT;
        assertEquals(ItemTouchHelper2.Callback.makeMovementFlags(dragFlags, 0), flags);
    }

    @Test
    public void testCanDropOver_SameType() {
        // Both tabs are regular: drop allowed.
        mPropertyModel.set(TabProperties.IS_PINNED, false);
        mTargetPropertyModel.set(TabProperties.IS_PINNED, false);

        assertTrue(mCallback.canDropOver(mRecyclerView, mViewHolder, mTargetViewHolder));

        // Both tabs are pinned: drop allowed.
        mPropertyModel.set(TabProperties.IS_PINNED, true);
        mTargetPropertyModel.set(TabProperties.IS_PINNED, true);

        assertTrue(mCallback.canDropOver(mRecyclerView, mViewHolder, mTargetViewHolder));
    }

    @Test
    public void testSetOnLongPressTabItemEventListener_WiresCallbackCorrectly() {
        mCallback.setOnLongPressTabItemEventListener(mOnLongPressListener);

        TabGridItemLongPressOrchestrator orchestrator =
                mCallback.getTabGridItemLongPressOrchestratorForTesting();

        assertNotNull(
                "Orchestrator should be initialized when listener is provided.", orchestrator);
    }

    @Test
    public void testOnSelectedChanged_DragStateTriggersOrchestrator() {
        // Set up the callback with a mock orchestrator so we can verify the execution.
        mCallback.setTabGridItemLongPressOrchestratorForTesting(mOrchestrator);

        // Create a real ViewHolder instance using an empty lambda for the ViewBinder.
        SimpleRecyclerViewAdapter.ViewHolder realViewHolder =
                new SimpleRecyclerViewAdapter.ViewHolder(mChildView, (model, view, key) -> {});

        // Inject a real PropertyModel to satisfy hasTabPropertiesModel().
        PropertyModel realPropertyModel =
                new PropertyModel.Builder(TabProperties.ALL_KEYS_TAB_GRID)
                        .with(TabListModel.CardProperties.CARD_TYPE, TabProperties.UiType.TAB)
                        .build();
        realViewHolder.model = realPropertyModel;

        mCallback.onSelectedChanged(realViewHolder, ItemTouchHelper.ACTION_STATE_DRAG);

        // Verify that the long-press pipeline correctly intercepts the dragging state change.
        verify(mOrchestrator)
                .onSelectedChanged(
                        realViewHolder.getBindingAdapterPosition(),
                        ItemTouchHelper.ACTION_STATE_DRAG);
    }

    @Test
    public void testCanDropOver_MixedType() {
        // Pinned dragging over regular: drop denied.
        mPropertyModel.set(TabProperties.IS_PINNED, true);
        mTargetPropertyModel.set(TabProperties.IS_PINNED, false);

        assertFalse(mCallback.canDropOver(mRecyclerView, mViewHolder, mTargetViewHolder));

        // Regular dragging over pinned: drop denied.
        mPropertyModel.set(TabProperties.IS_PINNED, false);
        mTargetPropertyModel.set(TabProperties.IS_PINNED, true);

        assertFalse(mCallback.canDropOver(mRecyclerView, mViewHolder, mTargetViewHolder));
    }

    @Test
    public void testOnMove_StandaloneTab() {
        // Verify onMove appropriately moves the tab in the TabModel based on bounds constraints.
        mPropertyModel.set(TabProperties.TAB_ID, 1);
        mTargetPropertyModel.set(TabProperties.TAB_ID, 2);

        when(mTab1.getIsPinned()).thenReturn(false);
        when(mTab2.getIsPinned()).thenReturn(false);
        when(mTabModel.getTabById(1)).thenReturn(mTab1);
        when(mTabModel.getTabById(2)).thenReturn(mTab2);

        when(mTabModel.indexOf(mTab2)).thenReturn(5);
        when(mTabModel.findFirstNonPinnedTabIndex()).thenReturn(0);

        assertTrue(mCallback.onMove(mRecyclerView, mViewHolder, mTargetViewHolder));

        verify(mTabModel).moveTab(1, 5);
    }

    @Test
    public void testOnMove_StandaloneTabToGroupHeader_Downward_Groups() {
        mPropertyModel.set(TabProperties.TAB_ID, 1);
        mPropertyModel.set(TabProperties.TAB_GROUP_ID, null);
        setItemViewType(mViewHolder, TabProperties.UiType.TAB);

        mTargetPropertyModel.set(TabProperties.TAB_ID, 2);
        Token destGroupId = new Token(1L, 2L);
        mTargetPropertyModel.set(TabProperties.TAB_GROUP_HEADER_ID, destGroupId); // It's a header.
        setItemViewType(mTargetViewHolder, TabProperties.UiType.TAB_GROUP);

        when(mTabModel.getTabById(1)).thenReturn(mTab1);
        when(mTabModel.getTabById(2)).thenReturn(mTab2);
        when(mTabModel.getTabsInGroup(TabGroupId.fromOptionalToken(destGroupId)))
                .thenReturn(List.of(mTab2));

        // distance > 0 -> dragging downward.
        setBindingAdapterPosition(mViewHolder, 0);
        setBindingAdapterPosition(mTargetViewHolder, 1);

        assertTrue(mCallback.onMove(mRecyclerView, mViewHolder, mTargetViewHolder));

        verify(mTabModel)
                .mergeListOfTabsToGroup(
                        List.of(mTab1), mTab2, 0, TabGroupMergeNotificationType.NOTIFY_ALWAYS);
    }

    @Test
    public void testOnMove_StandaloneTabToLowestGroupTab_Upward_Groups() {
        mPropertyModel.set(TabProperties.TAB_ID, 1);
        mPropertyModel.set(TabProperties.TAB_GROUP_ID, null);
        setItemViewType(mViewHolder, TabProperties.UiType.TAB);

        mTargetPropertyModel.set(TabProperties.TAB_ID, 2);
        Token destGroupId = new Token(1L, 2L);
        mTargetPropertyModel.set(TabProperties.TAB_GROUP_ID, destGroupId);
        setItemViewType(mTargetViewHolder, TabProperties.UiType.TAB);

        when(mTab2.getId()).thenReturn(2);
        when(mTabModel.getTabById(1)).thenReturn(mTab1);
        when(mTabModel.getTabById(2)).thenReturn(mTab2);

        // Mock target as lowest tab.
        when(mTabModel.getTabsInGroup(TabGroupId.fromOptionalToken(destGroupId)))
                .thenReturn(List.of(mTab3, mTab2));

        // distance < 0 -> dragging upward.
        setBindingAdapterPosition(mViewHolder, 2);
        setBindingAdapterPosition(mTargetViewHolder, 1);

        assertTrue(mCallback.onMove(mRecyclerView, mViewHolder, mTargetViewHolder));

        verify(mTabModel)
                .mergeListOfTabsToGroup(
                        List.of(mTab1), mTab2, null, TabGroupMergeNotificationType.NOTIFY_ALWAYS);
    }

    @Test
    public void testOnMove_ChildTab() {
        // Verify onMove appropriately moves the tab in the TabModel based on bounds constraints.
        mPropertyModel.set(TabProperties.TAB_ID, 1);
        Token groupId = new Token(1L, 2L);
        mPropertyModel.set(TabProperties.TAB_GROUP_ID, groupId);
        mTargetPropertyModel.set(TabProperties.TAB_ID, 2);
        mTargetPropertyModel.set(TabProperties.TAB_GROUP_ID, groupId);

        when(mTab1.getIsPinned()).thenReturn(false);
        when(mTab2.getIsPinned()).thenReturn(false);

        // Set a group ID to make it a child tab.
        when(mTab1.getTabGroupId()).thenReturn(TabGroupId.fromOptionalToken(groupId));

        when(mTabModel.getTabById(1)).thenReturn(mTab1);
        when(mTabModel.getTabById(2)).thenReturn(mTab2);

        when(mTabModel.indexOf(mTab2)).thenReturn(5);
        when(mTabModel.findFirstNonPinnedTabIndex()).thenReturn(0);

        assertTrue(mCallback.onMove(mRecyclerView, mViewHolder, mTargetViewHolder));

        verify(mTabModel).moveTab(1, 5);
    }

    // TODO(crbug.com/562590772): Remove once all surfaces use TabListDataProvider.
    @Test
    public void testOnMove_SolitaryChildTabWithoutDataProvider() {
        // Solitary child tab (group of 1) should move as a group via moveGroupToIndex.
        mPropertyModel.set(TabProperties.TAB_ID, 1);
        Token groupId = new Token(1L, 2L);
        mPropertyModel.set(TabProperties.TAB_GROUP_ID, groupId);
        mTargetPropertyModel.set(TabProperties.TAB_ID, 2);

        when(mTab1.getIsPinned()).thenReturn(false);
        when(mTab2.getIsPinned()).thenReturn(false);

        when(mTab1.getTabGroupId()).thenReturn(TabGroupId.fromOptionalToken(groupId));

        when(mTabModel.getTabById(1)).thenReturn(mTab1);
        when(mTabModel.getTabById(2)).thenReturn(mTab2);
        when(mTabModel.getTabCountForGroup(TabGroupId.fromOptionalToken(groupId))).thenReturn(1);

        when(mTabModel.indexOf(mTab2)).thenReturn(5);
        when(mTabModel.findFirstNonPinnedTabIndex()).thenReturn(0);

        assertTrue(mCallback.onMove(mRecyclerView, mViewHolder, mTargetViewHolder));

        verify(mTabModel).moveGroupToIndex(TabGroupId.fromRawToken(groupId), 5);
    }

    @Test
    public void testOnMove_SolitaryChild_MovesAsGroup() {
        VerticalTabListItemTouchHelperCallback callback = createCallback(mDataProvider);
        mPropertyModel.set(TabProperties.TAB_ID, 1);
        Token groupId = new Token(1L, 2L);
        mPropertyModel.set(TabProperties.TAB_GROUP_ID, groupId);
        mTargetPropertyModel.set(TabProperties.TAB_ID, 2);

        when(mTab1.getIsPinned()).thenReturn(false);
        when(mTab2.getIsPinned()).thenReturn(false);
        when(mTab1.getTabGroupId()).thenReturn(TabGroupId.fromOptionalToken(groupId));
        when(mTabModel.getTabById(1)).thenReturn(mTab1);
        when(mTabModel.getTabById(2)).thenReturn(mTab2);
        when(mDataProvider.getTabModelForTabId(1)).thenReturn(mTabModel);
        // Provider reports a solitary child while TabModel disagrees with 2 tabs.
        when(mDataProvider.getTabCountForGroup(TabGroupId.fromRawToken(groupId))).thenReturn(1);
        when(mTabModel.getTabCountForGroup(TabGroupId.fromRawToken(groupId))).thenReturn(2);
        when(mTabModel.indexOf(mTab2)).thenReturn(5);
        when(mTabModel.findFirstNonPinnedTabIndex()).thenReturn(0);

        assertTrue(callback.onMove(mRecyclerView, mViewHolder, mTargetViewHolder));

        verify(mTabModel).moveGroupToIndex(TabGroupId.fromRawToken(groupId), 5);
    }

    @Test
    public void testOnMove_ChildTab_InsideGroup() {
        // Verify onMove appropriately moves the tab in the TabModel when swapping with another
        // child tab in the same group that has more tabs.
        mPropertyModel.set(TabProperties.TAB_ID, 1);
        Token groupId = new Token(1L, 2L);
        mPropertyModel.set(TabProperties.TAB_GROUP_ID, groupId);
        mTargetPropertyModel.set(TabProperties.TAB_ID, 2);
        mTargetPropertyModel.set(TabProperties.TAB_GROUP_ID, groupId);

        when(mTab1.getIsPinned()).thenReturn(false);
        when(mTab2.getIsPinned()).thenReturn(false);
        when(mTab3.getIsPinned()).thenReturn(false);

        // All tabs are in the same group.
        when(mTab1.getTabGroupId()).thenReturn(TabGroupId.fromOptionalToken(groupId));
        when(mTab2.getTabGroupId()).thenReturn(TabGroupId.fromOptionalToken(groupId));
        when(mTab3.getTabGroupId()).thenReturn(TabGroupId.fromOptionalToken(groupId));

        when(mTabModel.getTabById(1)).thenReturn(mTab1);
        when(mTabModel.getTabById(2)).thenReturn(mTab2);

        // Set up the indices: tab1 at 4, tab2 at 5, tab3 at 6.
        when(mTabModel.indexOf(mTab2)).thenReturn(5);
        when(mTabModel.findFirstNonPinnedTabIndex()).thenReturn(0);

        // Distance > 0 (dragging downward).
        setBindingAdapterPosition(mViewHolder, 4);
        setBindingAdapterPosition(mTargetViewHolder, 5);

        assertTrue(mCallback.onMove(mRecyclerView, mViewHolder, mTargetViewHolder));

        // It should move to the index of tab2 (which is 5), NOT the end of the group (which would
        // be 6).
        verify(mTabModel).moveTab(1, 5);
    }

    @Test
    public void testOnMove_ChildTabToDifferentGroup_Ungroups() {
        mPropertyModel.set(TabProperties.TAB_ID, 1);
        Token groupId1 = new Token(1L, 2L);
        mPropertyModel.set(TabProperties.TAB_GROUP_ID, groupId1);
        setItemViewType(mViewHolder, TabProperties.UiType.TAB);

        mTargetPropertyModel.set(TabProperties.TAB_ID, 2);
        Token groupId2 = new Token(3L, 4L);
        mTargetPropertyModel.set(TabProperties.TAB_GROUP_ID, groupId2);
        setItemViewType(mTargetViewHolder, TabProperties.UiType.TAB);

        when(mTabModel.getTabById(1)).thenReturn(mTab1);
        when(mTab1.getTabGroupId()).thenReturn(TabGroupId.fromOptionalToken(groupId1));

        // distance > 0 -> dragging downward.
        setBindingAdapterPosition(mViewHolder, 0);
        setBindingAdapterPosition(mTargetViewHolder, 1);

        assertTrue(mCallback.onMove(mRecyclerView, mViewHolder, mTargetViewHolder));

        verify(mTabUngrouper).ungroupTabs(List.of(mTab1), true, false);
    }

    @Test
    public void testIsLongPressDragEnabled() {
        // Mouse input disables long press requirement for instant dragging.
        mCallback.setIsMouseInputSource(true);
        assertFalse(mCallback.isLongPressDragEnabled());

        // Touch input requires long press.
        mCallback.setIsMouseInputSource(false);
        assertTrue(mCallback.isLongPressDragEnabled());
    }

    @Test
    public void testOnSelectedChanged_Drag() {
        // Dragging highlights the selected card and activates it.
        setBindingAdapterPosition(mViewHolder, 0);

        when(mTabModel.getTabById(1)).thenReturn(mTab1);
        when(mTabModel.indexOf(mTab1)).thenReturn(0);
        when(mTabModel.index()).thenReturn(1);

        mCallback.onSelectedChanged(mViewHolder, ItemTouchHelper.ACTION_STATE_DRAG);

        assertEquals(
                TabListModel.AnimationStatus.SELECTED_CARD_ZOOM_IN,
                mPropertyModel.get(TabListModel.CardProperties.CARD_ANIMATION_STATUS));
        assertEquals(0.8f, mPropertyModel.get(TabListModel.CardProperties.CARD_ALPHA), 0.01f);
        verify(mTabModel).setIndex(0, TabSelectionType.FROM_DRAG);
    }

    @Test
    @EnableFeatures({ChromeFeatureList.ANDROID_VERTICAL_TABS})
    public void testOnSelectedChanged_Drag_ClearsMultiSelection() {
        setBindingAdapterPosition(mViewHolder, 0);

        when(mTabModel.getTabById(1)).thenReturn(mTab1);
        when(mTabModel.indexOf(mTab1)).thenReturn(0);
        when(mTabModel.index()).thenReturn(1);
        when(mTabModel.getMultiSelectedTabsCount()).thenReturn(2);

        mCallback.onSelectedChanged(mViewHolder, ItemTouchHelper.ACTION_STATE_DRAG);

        verify(mTabModel, org.mockito.Mockito.atLeastOnce()).clearMultiSelection(true);
    }

    @Test
    public void testOnSelectedChanged_StartsUndoBarThrottling() {
        when(mUndoBarThrottle.startThrottling()).thenReturn(THROTTLE_TOKEN);

        mCallback.onSelectedChanged(mViewHolder, ItemTouchHelper.ACTION_STATE_DRAG);

        verify(mUndoBarThrottle).startThrottling();
    }

    @Test
    public void testOnInterceptTouchEvent_ActionUp_StopsUndoBarThrottling() {
        when(mUndoBarThrottle.startThrottling()).thenReturn(THROTTLE_TOKEN);

        // Start drag to acquire token.
        mCallback.onSelectedChanged(mViewHolder, ItemTouchHelper.ACTION_STATE_DRAG);

        // Simulate touch up to release token.
        RecyclerView.OnItemTouchListener listener =
                VerticalTabListItemTouchHelperCallback.createBeforeOnItemTouchListener(mCallback);
        MotionEvent event = MotionEvent.obtain(0, 0, MotionEvent.ACTION_UP, 0f, 0f, 0);
        listener.onInterceptTouchEvent(mRecyclerView, event);

        verify(mUndoBarThrottle).stopThrottling(THROTTLE_TOKEN);
    }

    @Test
    public void testOnInterceptTouchEvent_ActionUpWhenNotThrottled_NeverCallsStopThrottling() {
        RecyclerView.OnItemTouchListener listener =
                VerticalTabListItemTouchHelperCallback.createBeforeOnItemTouchListener(mCallback);
        MotionEvent event = MotionEvent.obtain(0, 0, MotionEvent.ACTION_UP, 0f, 0f, 0);
        listener.onInterceptTouchEvent(mRecyclerView, event);

        verify(mUndoBarThrottle, never()).stopThrottling(anyInt());
    }

    @Test
    public void testClearView_StopsUndoBarThrottling() {
        when(mUndoBarThrottle.startThrottling()).thenReturn(THROTTLE_TOKEN);
        mCallback.onSelectedChanged(mViewHolder, ItemTouchHelper.ACTION_STATE_DRAG);

        mCallback.clearView(mRecyclerView, mViewHolder);

        verify(mUndoBarThrottle).stopThrottling(THROTTLE_TOKEN);
    }

    @Test
    public void testOnSelectedChanged_Idle_StopsUndoBarThrottling() {
        when(mUndoBarThrottle.startThrottling()).thenReturn(THROTTLE_TOKEN);
        mCallback.onSelectedChanged(mViewHolder, ItemTouchHelper.ACTION_STATE_DRAG);

        mCallback.onSelectedChanged(null, ItemTouchHelper.ACTION_STATE_IDLE);

        verify(mUndoBarThrottle).stopThrottling(THROTTLE_TOKEN);
    }

    @Test
    public void testOnSelectedChanged_NotifiesOnDragStateChangedCallback() {
        mCallback.setOnDragStateChangedCallback(mDragStateChangedCallback);

        // Transition to drag state.
        mCallback.onSelectedChanged(mViewHolder, ItemTouchHelper.ACTION_STATE_DRAG);
        verify(mDragStateChangedCallback).onResult(true);

        // Transition to idle state.
        mCallback.onSelectedChanged(null, ItemTouchHelper.ACTION_STATE_IDLE);
        verify(mDragStateChangedCallback).onResult(false);
    }

    // TODO(crbug.com/562590772): Remove once all surfaces use TabListDataProvider.
    @Test
    public void testClearView_AbortedByEsc_RevertsSingleTabWithoutDataProvider() {
        when(mTabModel.getTabById(1)).thenReturn(mTab1);
        when(mTabModel.indexOf(mTab1)).thenReturn(0);

        // Mimic a drag -> cancel (ESC key).
        mCallback.onSelectedChanged(mViewHolder, ItemTouchHelper.ACTION_STATE_DRAG);
        mCallback.markDragAbortedByEsc();
        mCallback.clearView(mRecyclerView, mViewHolder);

        verify(mTabModel).moveTab(1, 0);
    }

    // TODO(crbug.com/562590772): Remove once all surfaces use TabListDataProvider.
    @Test
    public void testClearView_AbortedByEsc_RevertsTabGroupWithoutDataProvider() {
        Token groupId = new Token(1L, 2L);
        when(mTab1.getId()).thenReturn(1);
        when(mTab1.getTabGroupId()).thenReturn(TabGroupId.fromOptionalToken(groupId));
        mPropertyModel.set(TabProperties.TAB_GROUP_HEADER_ID, groupId);
        setItemViewType(mViewHolder, TabProperties.UiType.TAB_GROUP);
        when(mTabModel.getTabById(1)).thenReturn(mTab1);
        when(mTabModel.getTabsInGroup(TabGroupId.fromOptionalToken(groupId)))
                .thenReturn(List.of(mTab1));
        when(mTabModel.indexOf(mTab1)).thenReturn(2);

        // Mimic a drag -> cancel (ESC key).
        mCallback.onSelectedChanged(mViewHolder, ItemTouchHelper.ACTION_STATE_DRAG);
        mCallback.markDragAbortedByEsc();
        mCallback.clearView(mRecyclerView, mViewHolder);

        verify(mTabModel).moveGroupToIndex(TabGroupId.fromRawToken(groupId), 2);
    }

    @Test
    public void testClearView_NotAbortedByEsc_DoesNotRevertTab() {
        when(mTabModel.getTabById(1)).thenReturn(mTab1);
        when(mTabModel.indexOf(mTab1)).thenReturn(0);

        // Mimic a drag without cancelling.
        mCallback.onSelectedChanged(mViewHolder, ItemTouchHelper.ACTION_STATE_DRAG);
        mCallback.clearView(mRecyclerView, mViewHolder);

        verify(mTabModel, never()).moveTab(anyInt(), anyInt());
        verify(mTabModel, never()).moveGroupToIndex(any(), anyInt());
    }

    @Test
    public void testOnSelectedChanged_Idle() {
        // Setup initial drag state.
        setBindingAdapterPosition(mViewHolder, 0);

        when(mTabModel.getTabById(1)).thenReturn(mTab1);
        when(mTabModel.indexOf(mTab1)).thenReturn(0);
        when(mTabModel.index()).thenReturn(1);

        mCallback.onSelectedChanged(mViewHolder, ItemTouchHelper.ACTION_STATE_DRAG);

        // Transition to idle clears the highlight.
        mCallback.onSelectedChanged(null, ItemTouchHelper.ACTION_STATE_IDLE);

        assertEquals(
                TabListModel.AnimationStatus.SELECTED_CARD_ZOOM_OUT,
                mPropertyModel.get(TabListModel.CardProperties.CARD_ANIMATION_STATUS));
        assertEquals(1.0f, mPropertyModel.get(TabListModel.CardProperties.CARD_ALPHA), 0.01f);
    }

    @Test
    public void testOnMove_updatesSelectedTabIndex() {
        // Setup initial drag state.
        setBindingAdapterPosition(mViewHolder, 0);

        when(mTabModel.getTabById(1)).thenReturn(mTab1);
        when(mTabModel.indexOf(mTab1)).thenReturn(0);
        when(mTabModel.index()).thenReturn(1);

        mCallback.onSelectedChanged(mViewHolder, ItemTouchHelper.ACTION_STATE_DRAG);

        // Move to a new position.
        setBindingAdapterPosition(mTargetViewHolder, 1);
        when(mTab2.getIsPinned()).thenReturn(false);
        when(mTabModel.getTabById(2)).thenReturn(mTab2);
        when(mTabModel.indexOf(mTab2)).thenReturn(1);
        when(mTabModel.findFirstNonPinnedTabIndex()).thenReturn(0);

        mCallback.onMove(mRecyclerView, mViewHolder, mTargetViewHolder);

        // Transition to idle should clear the highlight at the NEW position.
        mCallback.onSelectedChanged(null, ItemTouchHelper.ACTION_STATE_IDLE);

        assertEquals(
                TabListModel.AnimationStatus.SELECTED_CARD_ZOOM_OUT,
                mTargetPropertyModel.get(TabListModel.CardProperties.CARD_ANIMATION_STATUS));
        assertEquals(1.0f, mTargetPropertyModel.get(TabListModel.CardProperties.CARD_ALPHA), 0.01f);
    }

    // TODO(crbug.com/562590772): Remove once all surfaces use TabListDataProvider.
    @Test
    public void testCreateMouseDragDetector_ActionDownSelectsTabWithoutDataProvider() {
        RecyclerView.OnItemTouchListener listener =
                mCallback.createMouseDragDetector(mItemTouchHelper);

        MotionEvent event = createMouseEvent(MotionEvent.ACTION_DOWN, 10f, 10f);

        when(mTabModel.getTabById(1)).thenReturn(mTab1);
        when(mTabModel.indexOf(mTab1)).thenReturn(0);
        when(mTabModel.index()).thenReturn(1);

        boolean intercepted = listener.onInterceptTouchEvent(mRecyclerView, event);

        assertFalse(intercepted);
        verify(mTabModel).setIndex(0, TabSelectionType.FROM_USER);

        event.recycle();
    }

    @Test
    public void testCreateMouseDragDetector_ActionDown_SelectsTab() {
        VerticalTabListItemTouchHelperCallback callback = createCallback(mDataProvider);
        RecyclerView.OnItemTouchListener listener =
                callback.createMouseDragDetector(mItemTouchHelper);

        MotionEvent event = createMouseEvent(MotionEvent.ACTION_DOWN, /* x= */ 10f, /* y= */ 10f);

        when(mDataProvider.getTabModelForTabId(1)).thenReturn(mTabModel);
        when(mDataProvider.getTabById(1)).thenReturn(mTab1);
        when(mTabModel.getTabById(1)).thenReturn(null);
        when(mTabModel.indexOf(mTab1)).thenReturn(0);
        when(mTabModel.index()).thenReturn(1);

        boolean intercepted = listener.onInterceptTouchEvent(mRecyclerView, event);

        assertFalse(intercepted);
        verify(mTabModel).setIndex(0, TabSelectionType.FROM_USER);

        event.recycle();
    }

    @Test
    @EnableFeatures({ChromeFeatureList.ANDROID_VERTICAL_TABS})
    public void testCreateMouseDragDetector_ActionDownSelectsTab_ClearsMultiSelection() {
        RecyclerView.OnItemTouchListener listener =
                mCallback.createMouseDragDetector(mItemTouchHelper);

        MotionEvent event = createMouseEvent(MotionEvent.ACTION_DOWN, 10f, 10f);

        when(mTabModel.getTabById(1)).thenReturn(mTab1);
        when(mTabModel.indexOf(mTab1)).thenReturn(0);
        when(mTabModel.index()).thenReturn(1);
        when(mTabModel.getMultiSelectedTabsCount()).thenReturn(2);

        assertFalse(listener.onInterceptTouchEvent(mRecyclerView, event));
        verify(mTabModel).setIndex(0, TabSelectionType.FROM_USER);
        verify(mTabModel, org.mockito.Mockito.atLeastOnce()).clearMultiSelection(true);

        event.recycle();
    }

    @Test
    public void testCreateMouseDragDetector_ActionMoveTriggersDrag() {
        int touchSlop = ViewConfiguration.get(mContext).getScaledTouchSlop();

        RecyclerView.OnItemTouchListener listener =
                mCallback.createMouseDragDetector(mItemTouchHelper);

        Runnable dragStartCallback = Mockito.mock(Runnable.class);
        mCallback.setOnDragStartCallback(dragStartCallback);

        // 1. ACTION_DOWN.
        MotionEvent downEvent = createMouseEvent(MotionEvent.ACTION_DOWN, 10f, 10f);

        // Stub tab model to avoid NPE during selection in ACTION_DOWN.
        when(mTabModel.getTabById(1)).thenReturn(mTab1);
        when(mTabModel.indexOf(mTab1)).thenReturn(0);
        when(mTabModel.index()).thenReturn(1);

        listener.onInterceptTouchEvent(mRecyclerView, downEvent);

        // 2. ACTION_MOVE (exceeding slop).
        float moveY = 10f + (touchSlop / 4f) + 5f;
        MotionEvent moveEvent = createMouseEvent(MotionEvent.ACTION_MOVE, /* x= */ 10f, moveY);

        assertFalse(listener.onInterceptTouchEvent(mRecyclerView, moveEvent));
        verify(mItemTouchHelper).startDrag(mViewHolder);
        verify(dragStartCallback).run();

        downEvent.recycle();
        moveEvent.recycle();
    }

    @Test
    public void testOnChildDraw_TriggersDragStartCallbackOnDisplacement() {
        Runnable dragStartCallback = Mockito.mock(Runnable.class);
        mCallback.setOnDragStartCallback(dragStartCallback);
        mCallback.setTabGridItemLongPressOrchestratorForTesting(mOrchestrator);

        // Displacement within threshold (e.g. 1dp <= threshold).
        mCallback.onChildDraw(
                mCanvas,
                mRecyclerView,
                mViewHolder,
                /* dX= */ 1f,
                /* dY= */ 1f,
                ItemTouchHelper.ACTION_STATE_DRAG,
                /* isCurrentlyActive= */ true);
        verify(dragStartCallback, never()).run();

        // Displacement exceeding threshold (> cancel threshold).
        float largeDisplacement = mCallback.getLongPressDpCancelThresholdForTesting() + 5f;
        mCallback.onChildDraw(
                mCanvas,
                mRecyclerView,
                mViewHolder,
                /* dX= */ 0f,
                /* dY= */ largeDisplacement,
                ItemTouchHelper.ACTION_STATE_DRAG,
                /* isCurrentlyActive= */ true);
        verify(dragStartCallback).run();

        // Subsequent onChildDraw calls should not re-trigger the callback (one-shot latch).
        mCallback.onChildDraw(
                mCanvas,
                mRecyclerView,
                mViewHolder,
                /* dX= */ 0f,
                /* dY= */ largeDisplacement + 10f,
                ItemTouchHelper.ACTION_STATE_DRAG,
                /* isCurrentlyActive= */ true);
        verify(dragStartCallback, times(1)).run();
    }

    @Test
    public void testCreateMouseDragDetector_CloseButtonClickNoDragNoSelect() {
        RecyclerView.OnItemTouchListener listener =
                mCallback.createMouseDragDetector(mItemTouchHelper);

        // Setup views.
        mActionButton.setId(R.id.action_button);
        FrameLayout.LayoutParams buttonParams = new FrameLayout.LayoutParams(50, 50);
        buttonParams.leftMargin = 100;
        buttonParams.topMargin = 100;
        mItemView.addView(mActionButton, buttonParams);
        RobolectricUtil.runAllBackgroundAndUi();

        // Click at (120, 120) relative to RecyclerView (inside the close button).
        MotionEvent downEvent =
                createMouseEvent(MotionEvent.ACTION_DOWN, /* x= */ 120f, /* y= */ 120f);

        // ACTION_DOWN.
        boolean intercepted = listener.onInterceptTouchEvent(mRecyclerView, downEvent);
        assertFalse(intercepted);

        // Verify no tab selection occurred.
        verify(mTabModel, never()).setIndex(anyInt(), anyInt());

        // ACTION_MOVE (should not drag).
        int touchSlop = ViewConfiguration.get(mContext).getScaledTouchSlop();
        MotionEvent moveEvent =
                createMouseEvent(MotionEvent.ACTION_MOVE, /* x= */ 120f, /* y= */ 120f + touchSlop);
        listener.onInterceptTouchEvent(mRecyclerView, moveEvent);

        verify(mItemTouchHelper, never()).startDrag(any());

        downEvent.recycle();
        moveEvent.recycle();
    }

    @Test
    public void testCreateMouseDragDetector_GroupHeaderNoSelectButDrags() {
        int touchSlop = ViewConfiguration.get(mContext).getScaledTouchSlop();

        RecyclerView.OnItemTouchListener listener =
                mCallback.createMouseDragDetector(mItemTouchHelper);

        // Set up ViewHolder as TAB_GROUP header.
        PropertyModel groupHeaderModel =
                new PropertyModel.Builder(TabProperties.ALL_KEYS_TAB_GRID).build();
        SimpleRecyclerViewAdapter.ViewHolder headerViewHolder =
                new SimpleRecyclerViewAdapter.ViewHolder(mHeaderView, /* binder= */ null);
        headerViewHolder.model = groupHeaderModel;
        setItemViewType(headerViewHolder, TabProperties.UiType.TAB_GROUP);

        // ACTION_DOWN.
        MotionEvent downEvent = createMouseEvent(MotionEvent.ACTION_DOWN, 10f, 10f);
        attachRecyclerViewChildren(headerViewHolder);

        listener.onInterceptTouchEvent(mRecyclerView, downEvent);

        // Verify NO tab selection occurred.
        verify(mTabModel, never()).setIndex(anyInt(), anyInt());

        // ACTION_MOVE (should still drag).
        float moveY = 10f + (touchSlop / 4f) + 5f;
        MotionEvent moveEvent = createMouseEvent(MotionEvent.ACTION_MOVE, 10f, moveY);

        listener.onInterceptTouchEvent(mRecyclerView, moveEvent);

        // Verify drag WAS triggered.
        verify(mItemTouchHelper).startDrag(headerViewHolder);

        downEvent.recycle();
        moveEvent.recycle();
    }

    @Test
    public void testCreateMouseDragDetector_RightClickIgnored() {
        RecyclerView.OnItemTouchListener listener =
                mCallback.createMouseDragDetector(mItemTouchHelper);

        // Simulate a RIGHT click (BUTTON_SECONDARY).
        MotionEvent event =
                createMouseEvent(MotionEvent.ACTION_DOWN, 10f, 10f, MotionEvent.BUTTON_SECONDARY);

        when(mTabModel.getTabById(1)).thenReturn(mTab1);
        when(mTabModel.indexOf(mTab1)).thenReturn(0);
        when(mTabModel.index()).thenReturn(1);

        boolean intercepted = listener.onInterceptTouchEvent(mRecyclerView, event);

        assertFalse(intercepted);
        verify(mTabModel, never()).setIndex(anyInt(), anyInt());

        event.recycle();
    }

    @Test
    public void testCanDropOver_GroupHeaderOnChild() {
        // Current is a group header.
        setItemViewType(mViewHolder, TabProperties.UiType.TAB_GROUP);
        Token groupId = new Token(1L, 2L);
        mPropertyModel.set(TabProperties.TAB_GROUP_HEADER_ID, groupId);

        // Target is a tab in the same group.
        setItemViewType(mTargetViewHolder, TabProperties.UiType.TAB);
        mTargetPropertyModel.set(TabProperties.TAB_ID, 2);
        mTargetPropertyModel.set(TabProperties.TAB_GROUP_ID, groupId);

        // Dragging a group over its own child is blocked.
        assertFalse(mCallback.canDropOver(mRecyclerView, mViewHolder, mTargetViewHolder));

        // Different group.
        Token differentGroupId = new Token(3L, 4L);
        mTargetPropertyModel.set(TabProperties.TAB_GROUP_ID, differentGroupId);
        // Dragging a group over a child of another group should still be atomic (return false).
        assertFalse(mCallback.canDropOver(mRecyclerView, mViewHolder, mTargetViewHolder));
    }

    @Test
    public void testOnMove_GroupHeader_Downward() {
        Token groupId = new Token(1L, 2L);
        when(mTab1.getTabGroupId()).thenReturn(TabGroupId.fromOptionalToken(groupId));
        mPropertyModel.set(TabProperties.TAB_GROUP_HEADER_ID, groupId);
        setItemViewType(mViewHolder, TabProperties.UiType.TAB_GROUP);
        mTargetPropertyModel.set(TabProperties.TAB_ID, 2);
        Token destGroupId = new Token(3L, 4L);
        mTargetPropertyModel.set(TabProperties.TAB_GROUP_ID, destGroupId);

        setBindingAdapterPosition(mViewHolder, 0);
        setBindingAdapterPosition(mTargetViewHolder, 5);

        when(mTab1.getIsPinned()).thenReturn(false);
        when(mTab2.getIsPinned()).thenReturn(false);
        when(mTab3.getIsPinned()).thenReturn(false);

        when(mTabModel.getTabById(1)).thenReturn(mTab1);
        when(mTabModel.getTabById(2)).thenReturn(mTab2);

        List<Tab> destinationGroup = List.of(mTab2, mTab3);
        when(mTabModel.getTabsInGroup(TabGroupId.fromOptionalToken(destGroupId)))
                .thenReturn(destinationGroup);

        when(mTabModel.indexOf(mTab2)).thenReturn(5);
        when(mTabModel.indexOf(mTab3)).thenReturn(6);
        when(mTabModel.findFirstNonPinnedTabIndex()).thenReturn(0);

        assertTrue(mCallback.onMove(mRecyclerView, mViewHolder, mTargetViewHolder));

        // For distance > 0, should use getLastTabModelIndexForList (which is 6).
        verify(mTabModel).moveGroupToIndex(TabGroupId.fromRawToken(groupId), 6);
    }

    @Test
    public void testOnMove_GroupHeader_Upward() {
        Token groupId = new Token(1L, 2L);
        when(mTab1.getTabGroupId()).thenReturn(TabGroupId.fromOptionalToken(groupId));
        mPropertyModel.set(TabProperties.TAB_GROUP_HEADER_ID, groupId);
        setItemViewType(mViewHolder, TabProperties.UiType.TAB_GROUP);
        mTargetPropertyModel.set(TabProperties.TAB_ID, 2);
        Token destGroupId = new Token(3L, 4L);
        mTargetPropertyModel.set(TabProperties.TAB_GROUP_ID, destGroupId);

        setBindingAdapterPosition(mViewHolder, 5);
        setBindingAdapterPosition(mTargetViewHolder, 0);

        when(mTab1.getIsPinned()).thenReturn(false);
        when(mTab2.getIsPinned()).thenReturn(false);
        when(mTab3.getIsPinned()).thenReturn(false);

        when(mTabModel.getTabById(1)).thenReturn(mTab1);
        when(mTabModel.getTabById(2)).thenReturn(mTab2);

        List<Tab> destinationGroup = List.of(mTab2, mTab3);
        when(mTabModel.getTabsInGroup(TabGroupId.fromOptionalToken(destGroupId)))
                .thenReturn(destinationGroup);

        when(mTabModel.indexOf(mTab2)).thenReturn(0);
        when(mTabModel.indexOf(mTab3)).thenReturn(1);
        when(mTabModel.findFirstNonPinnedTabIndex()).thenReturn(0);

        assertTrue(mCallback.onMove(mRecyclerView, mViewHolder, mTargetViewHolder));

        // For distance < 0, should use getFirstTabModelIndexForList (which is 0).
        verify(mTabModel).moveGroupToIndex(TabGroupId.fromRawToken(groupId), 0);
    }

    // TODO(crbug.com/562590772): Remove once all surfaces use TabListDataProvider.
    @Test
    public void testOnSelectedChanged_DragGroupHeader_HighlightsChildrenWithoutDataProvider() {
        setupDragGroupHeaderState();

        // Verify selectTabForGroup sets the index.
        verify(mTabModel).setIndex(0, TabSelectionType.FROM_DRAG);

        // Verify child is highlighted.
        assertTrue(mTargetPropertyModel.get(TabProperties.IS_SELECTED));
    }

    // TODO(crbug.com/562590772): Remove once all surfaces use TabListDataProvider.
    @Test
    public void testOnSelectedChanged_DragGroupHeader_PreservesSelectionWithoutDataProvider() {
        Token groupId = new Token(1L, 2L);
        setBindingAdapterPosition(mViewHolder, 0);
        setItemViewType(mViewHolder, TabProperties.UiType.TAB_GROUP);
        mPropertyModel.set(TabProperties.TAB_GROUP_HEADER_ID, groupId);

        when(mTab1.getId()).thenReturn(1);
        when(mTab2.getId()).thenReturn(2);

        when(mTabModel.getTabsInGroup(TabGroupId.fromOptionalToken(groupId)))
                .thenReturn(List.of(mTab1, mTab2));

        // Setup mModel indices.
        when(mTabModel.indexOf(mTab1)).thenReturn(0);
        when(mTabModel.indexOf(mTab2)).thenReturn(1);
        // Current active tab index is 1, which corresponds to tab2.
        when(mTabModel.index()).thenReturn(1);
        when(mTabModel.getTabAt(1)).thenReturn(mTab2);

        mCallback.onSelectedChanged(mViewHolder, ItemTouchHelper.ACTION_STATE_DRAG);

        // Since tab2 is already selected and it belongs to the group being dragged,
        // we shouldn't change the selection index.
        verify(mTabModel, never()).setIndex(anyInt(), anyInt());
    }

    @Test
    public void testOnSelectedChanged_DragCollapsedGroupHeader_DoesNotSelectTab() {
        Token groupId = new Token(1L, 2L);
        setBindingAdapterPosition(mViewHolder, 0);
        setItemViewType(mViewHolder, TabProperties.UiType.TAB_GROUP);
        mPropertyModel.set(TabProperties.TAB_GROUP_HEADER_ID, groupId);
        mPropertyModel.set(TabProperties.IS_COLLAPSED, true);

        when(mTab1.getId()).thenReturn(1);
        when(mTab2.getId()).thenReturn(2);

        when(mTabModel.getTabsInGroup(TabGroupId.fromOptionalToken(groupId)))
                .thenReturn(List.of(mTab1, mTab2));

        // Setup mModel indices.
        when(mTabModel.indexOf(mTab1)).thenReturn(0);
        when(mTabModel.indexOf(mTab2)).thenReturn(1);
        // Current active tab index (mTab3 is active, outside this group).
        when(mTabModel.index()).thenReturn(2);
        when(mTabModel.getTabAt(2)).thenReturn(mTab3);

        mCallback.onSelectedChanged(mViewHolder, ItemTouchHelper.ACTION_STATE_DRAG);

        // The group is collapsed, so the active tab should not change.
        verify(mTabModel, never()).setIndex(anyInt(), anyInt());
    }

    @Test
    public void testOnSelectedChanged_Idle_ClearsHighlight() {
        setupDragGroupHeaderState();

        // Transition to IDLE.
        mCallback.onSelectedChanged(null, ItemTouchHelper.ACTION_STATE_IDLE);

        // Verify highlight cleared.
        assertFalse(mTargetPropertyModel.get(TabProperties.IS_SELECTED));
    }

    @Test
    public void testOnSelectedChanged_GroupHeader_UpdatesInactiveChildren() {
        VerticalTabListItemTouchHelperCallback callback = createCallback(mDataProvider);
        Token groupId = new Token(1L, 2L);
        setBindingAdapterPosition(mViewHolder, 0);
        setItemViewType(mViewHolder, TabProperties.UiType.TAB_GROUP);
        mPropertyModel.set(TabProperties.TAB_GROUP_HEADER_ID, groupId);

        when(mTab1.getId()).thenReturn(1);
        when(mTab2.getId()).thenReturn(2);
        when(mTab3.getId()).thenReturn(3);
        when(mDataProvider.getTabsInGroup(TabGroupId.fromRawToken(groupId)))
                .thenReturn(List.of(mTab1, mTab2));
        when(mDataProvider.getTabModelForTabGroupId(TabGroupId.fromRawToken(groupId)))
                .thenReturn(mTabModel);
        when(mTabModel.getTabsInGroup(TabGroupId.fromRawToken(groupId))).thenReturn(List.of());
        when(mTabModel.indexOf(mTab1)).thenReturn(0);
        when(mTabModel.indexOf(mTab2)).thenReturn(1);
        when(mTabModel.index()).thenReturn(1);
        // Provider says mTab3 is selected while TabModel says mTab2, so mTab2 gets highlighted.
        when(mTabModel.getTabAt(1)).thenReturn(mTab2);
        when(mDataProvider.getSelectedTab()).thenReturn(mTab3);

        callback.onSelectedChanged(mViewHolder, ItemTouchHelper.ACTION_STATE_DRAG);
        assertTrue(mTargetPropertyModel.get(TabProperties.IS_SELECTED));
        verify(mTabModel).setIndex(0, TabSelectionType.FROM_DRAG);

        // On idle, provider says mTab2 is now selected while TabModel says mTab3, so mTab2 stays
        // highlighted.
        when(mTabModel.getTabAt(1)).thenReturn(mTab3);
        when(mDataProvider.getSelectedTab()).thenReturn(mTab2);

        callback.onSelectedChanged(/* viewHolder= */ null, ItemTouchHelper.ACTION_STATE_IDLE);
        assertTrue(mTargetPropertyModel.get(TabProperties.IS_SELECTED));
    }

    @Test
    public void testOnSelectedChanged_GroupHeader_PreservesSelection() {
        VerticalTabListItemTouchHelperCallback callback = createCallback(mDataProvider);
        Token groupId = new Token(1L, 2L);
        setBindingAdapterPosition(mViewHolder, 0);
        setItemViewType(mViewHolder, TabProperties.UiType.TAB_GROUP);
        mPropertyModel.set(TabProperties.TAB_GROUP_HEADER_ID, groupId);

        when(mTab1.getId()).thenReturn(1);
        when(mTab2.getId()).thenReturn(2);
        when(mDataProvider.getTabsInGroup(TabGroupId.fromRawToken(groupId)))
                .thenReturn(List.of(mTab1, mTab2));
        when(mDataProvider.getTabModelForTabGroupId(TabGroupId.fromRawToken(groupId)))
                .thenReturn(mTabModel);
        when(mTabModel.indexOf(mTab1)).thenReturn(0);
        when(mTabModel.indexOf(mTab2)).thenReturn(1);
        when(mTabModel.index()).thenReturn(1);
        // Provider says mTab2 in the group is selected while TabModel says mTab3 outside it.
        when(mDataProvider.getSelectedTab()).thenReturn(mTab2);
        when(mTabModel.getTabAt(1)).thenReturn(mTab3);

        callback.onSelectedChanged(mViewHolder, ItemTouchHelper.ACTION_STATE_DRAG);

        verify(mTabModel, never()).setIndex(anyInt(), anyInt());
    }

    @Test
    public void testOnChildDraw_DragsGroupChildren() {
        setItemViewType(mViewHolder, TabProperties.UiType.TAB_GROUP);
        Token groupId = new Token(1L, 2L);
        mPropertyModel.set(TabProperties.TAB_GROUP_HEADER_ID, groupId);

        // Child view inside group.
        SimpleRecyclerViewAdapter.ViewHolder childVH1 =
                createChildViewHolder(mChildView, 2, groupId);
        View childView1 = childVH1.itemView;

        // Child view outside group.
        SimpleRecyclerViewAdapter.ViewHolder childVH2 =
                createChildViewHolder(mChildView2, 3, new Token(3L, 4L));
        View childView2 = childVH2.itemView;

        attachRecyclerViewChildren(childVH1, childVH2);
        mItemView.layout(0, 100, 100, 200);
        childView1.setElevation(4f);

        mCallback.onChildDraw(
                mCanvas,
                mRecyclerView,
                mViewHolder,
                10f,
                20f,
                ItemTouchHelper.ACTION_STATE_DRAG,
                true);

        // Child 1 inside group should move.
        assertEquals(20f, childView1.getTranslationY(), 0.01f);
        assertEquals(5f, childView1.getTranslationZ(), 0.01f);

        // Child 2 outside group should NOT move.
        assertEquals(0f, childView2.getTranslationY(), 0.01f);
    }

    @Test
    public void testClearView_RestoresChildren() {
        Token groupId = new Token(1L, 2L);
        // Setup a child view to simulate a drag in progress.
        SimpleRecyclerViewAdapter.ViewHolder childVH1 =
                createChildViewHolder(mChildView, 2, groupId);
        View childView1 = childVH1.itemView;

        // Header view.
        setItemViewType(mViewHolder, TabProperties.UiType.TAB_GROUP);
        mPropertyModel.set(TabProperties.TAB_GROUP_HEADER_ID, groupId);

        attachRecyclerViewChildren(childVH1);
        mItemView.layout(0, 100, 100, 200);

        // Call onChildDraw to simulate an ongoing drag that populates internal view state.
        mViewHolder.itemView.setElevation(5f);
        childView1.setElevation(2f);
        mCallback.onChildDraw(
                mCanvas,
                mRecyclerView,
                mViewHolder,
                10f,
                20f,
                ItemTouchHelper.ACTION_STATE_DRAG,
                true);

        // Call clearView.
        mCallback.clearView(mRecyclerView, mViewHolder);

        // Restores to 0.
        assertEquals(0f, childView1.getTranslationY(), 0.01f);
        assertEquals(0f, childView1.getTranslationZ(), 0.01f);
    }

    @Test
    public void testOnChildDraw_SolitaryChild_HeaderScrolledOff_DoesNotResetOtherRows() {
        // Drag a group's only tab; its header (whose TAB_ID matches the tab) moves with it.
        Token groupId = new Token(1L, 2L);
        mPropertyModel.set(TabProperties.TAB_GROUP_ID, groupId);
        when(mTabModel.getTabCountForGroup(TabGroupId.fromRawToken(groupId))).thenReturn(1);
        SimpleRecyclerViewAdapter.ViewHolder headerHolder =
                createGroupHeaderViewHolder(groupId, 100, 50);
        headerHolder.model.set(TabProperties.TAB_ID, 1);
        mockRecyclerViewChildren(mViewHolder, headerHolder);

        mCallback.onChildDraw(
                mCanvas,
                mRecyclerView,
                mViewHolder,
                /* dX= */ 0f,
                /* dY= */ 20f,
                ItemTouchHelper.ACTION_STATE_DRAG,
                /* isCurrentlyActive= */ true);
        assertEquals(20f, headerHolder.itemView.getTranslationY(), 0.01f);

        // The header scrolls off while another group's header, with the same TAB_ID, is shown.
        SimpleRecyclerViewAdapter.ViewHolder otherHeaderHolder =
                createGroupHeaderViewHolder(new Token(3L, 4L), 100, 50);
        otherHeaderHolder.model.set(TabProperties.TAB_ID, 1);
        mockRecyclerViewChildren(mViewHolder, otherHeaderHolder);
        otherHeaderHolder.itemView.setTranslationY(7f);

        mCallback.onChildDraw(
                mCanvas,
                mRecyclerView,
                mViewHolder,
                /* dX= */ 0f,
                /* dY= */ 20f,
                ItemTouchHelper.ACTION_STATE_DRAG,
                /* isCurrentlyActive= */ true);

        // Neither the dragged tab nor the other group's header is reset.
        assertEquals(20f, mViewHolder.itemView.getTranslationY(), 0.01f);
        assertEquals(7f, otherHeaderHolder.itemView.getTranslationY(), 0.01f);
        // The scrolled-off header is restored.
        assertEquals(0f, headerHolder.itemView.getTranslationY(), 0.01f);
    }

    @Test
    public void testOnChildDraw_GroupHeader_FirstChildScrolledOff_DoesNotResetDraggedHeader() {
        // Drag a group header whose TAB_ID matches its first tab.
        Token groupId = new Token(1L, 2L);
        setItemViewType(mViewHolder, TabProperties.UiType.TAB_GROUP);
        mPropertyModel.set(TabProperties.TAB_GROUP_HEADER_ID, groupId);
        mPropertyModel.set(TabProperties.TAB_ID, 2);
        SimpleRecyclerViewAdapter.ViewHolder childHolder1 =
                createGroupChildViewHolder(2, groupId, 100, 60);
        SimpleRecyclerViewAdapter.ViewHolder childHolder2 =
                createGroupChildViewHolder(3, groupId, 100, 60);
        mockRecyclerViewChildren(mViewHolder, childHolder1, childHolder2);

        mCallback.onChildDraw(
                mCanvas,
                mRecyclerView,
                mViewHolder,
                /* dX= */ 0f,
                /* dY= */ 20f,
                ItemTouchHelper.ACTION_STATE_DRAG,
                /* isCurrentlyActive= */ true);

        // The first tab scrolls off.
        mockRecyclerViewChildren(mViewHolder, childHolder2);

        mCallback.onChildDraw(
                mCanvas,
                mRecyclerView,
                mViewHolder,
                /* dX= */ 0f,
                /* dY= */ 20f,
                ItemTouchHelper.ACTION_STATE_DRAG,
                /* isCurrentlyActive= */ true);

        assertEquals(20f, mViewHolder.itemView.getTranslationY(), 0.01f);
        assertEquals(20f, childHolder2.itemView.getTranslationY(), 0.01f);
        assertEquals(0f, childHolder1.itemView.getTranslationY(), 0.01f);
    }

    @Test
    public void testCanDropOver_StandaloneTabOnGroupChild_ReturnsTrue() {
        mPropertyModel.set(TabProperties.IS_PINNED, false);
        mTargetPropertyModel.set(TabProperties.IS_PINNED, false);

        // Make current a standalone tab.
        setItemViewType(mViewHolder, TabProperties.UiType.TAB);

        // Make target a child tab.
        setItemViewType(mTargetViewHolder, TabProperties.UiType.TAB);
        Token groupId = new Token(1L, 2L);
        mTargetPropertyModel.set(TabProperties.TAB_GROUP_ID, groupId);

        assertTrue(mCallback.canDropOver(mRecyclerView, mViewHolder, mTargetViewHolder));
    }

    @Test
    public void testGetBoundingBox_DraggingGroup_ExpandsTargetGroup() {
        // Initialize mRecyclerViewSupplier in callback.
        mCallback.getMovementFlags(mRecyclerView, mViewHolder);

        // Setup currently dragged item (mViewHolder) as a group header.
        setItemViewType(mViewHolder, TabProperties.UiType.TAB_GROUP);
        mPropertyModel.set(TabProperties.TAB_GROUP_HEADER_ID, new Token(1L, 2L));
        mCallback.onSelectedChanged(mViewHolder, ItemTouchHelper.ACTION_STATE_DRAG);

        // Setup target item as a group header.
        setItemViewType(mTargetViewHolder, TabProperties.UiType.TAB_GROUP);
        Token targetGroupId = new Token(3L, 4L);
        mTargetPropertyModel.set(TabProperties.TAB_GROUP_HEADER_ID, targetGroupId);

        // Add a child tab to the target group in the RecyclerView.
        SimpleRecyclerViewAdapter.ViewHolder childVH =
                createChildViewHolder(mChildView, TabModel.INVALID_TAB_INDEX, targetGroupId);
        View childView = childVH.itemView;
        attachRecyclerViewChildren(childVH);

        // Target view bounds and child view bounds (below target header).
        mTargetViewHolder.itemView.layout(10, 100, 1000, 200);
        childView.layout(20, 200, 990, 300);

        Rect bounds = new Rect();
        mCallback.getBoundingBox(mTargetViewHolder, bounds);

        // Should be expanded to include the child.
        assertEquals(new Rect(10, 100, 1000, 300), bounds);
    }

    @Test
    public void testGetBoundingBox_DraggingTab_DoesNotExpandTargetGroup() {
        // Initialize mRecyclerViewSupplier in callback.
        mCallback.getMovementFlags(mRecyclerView, mViewHolder);

        // Setup currently dragged item (mViewHolder) as a normal tab.
        setItemViewType(mViewHolder, TabProperties.UiType.TAB);
        mCallback.onSelectedChanged(mViewHolder, ItemTouchHelper.ACTION_STATE_DRAG);

        // Setup target item as a group header.
        setItemViewType(mTargetViewHolder, TabProperties.UiType.TAB_GROUP);
        Token targetGroupId = new Token(3L, 4L);
        mTargetPropertyModel.set(TabProperties.TAB_GROUP_HEADER_ID, targetGroupId);

        // Add a child tab to the target group in the RecyclerView.
        SimpleRecyclerViewAdapter.ViewHolder childVH =
                createChildViewHolder(mChildView, TabModel.INVALID_TAB_INDEX, targetGroupId);
        View childView = childVH.itemView;
        attachRecyclerViewChildren(childVH);

        // Target view bounds and child view bounds.
        mTargetViewHolder.itemView.layout(10, 100, 1000, 200);
        childView.layout(20, 200, 990, 300);

        Rect bounds = new Rect();
        mCallback.getBoundingBox(mTargetViewHolder, bounds);

        // Should NOT be expanded because we are dragging a tab, not a group.
        assertEquals(new Rect(10, 100, 1000, 200), bounds);
    }

    @Test
    public void testChooseDropTarget_VerticalDrag_SwapsAtCenter() {
        // Setup currently dragged item (mViewHolder) as a normal tab.
        setItemViewType(mViewHolder, TabProperties.UiType.TAB);
        mCallback.onSelectedChanged(mViewHolder, ItemTouchHelper.ACTION_STATE_DRAG);

        // selected view layout.
        mViewHolder.itemView.layout(0, 0, 100, 100);

        // Setup target item.
        setItemViewType(mTargetViewHolder, TabProperties.UiType.TAB);
        mTargetViewHolder.itemView.layout(0, 150, 100, 250); // Center is y=200.

        List<RecyclerView.ViewHolder> targets = List.of(mTargetViewHolder);

        // Scenario 1: Drag downward, leading edge (bottom) is at y=190.
        // It has NOT crossed the center of target (y=200).
        RecyclerView.ViewHolder winner1 = mCallback.chooseDropTarget(mViewHolder, targets, 0, 90);
        assertNull(winner1);

        // Scenario 2: Drag downward, leading edge (bottom) is at y=210.
        // It HAS crossed the center of target (y=200).
        RecyclerView.ViewHolder winner2 = mCallback.chooseDropTarget(mViewHolder, targets, 0, 110);
        assertEquals(mTargetViewHolder, winner2);

        // Scenario 3: Drag upward, target is above selected.
        mTargetViewHolder.itemView.layout(0, -200, 100, -100); // Center is y=-150.

        // Drag upward, leading edge (top) is at y=-140.
        // It has NOT crossed the center of target (y=-150).
        RecyclerView.ViewHolder winner3 = mCallback.chooseDropTarget(mViewHolder, targets, 0, -140);
        assertNull(winner3);

        // Drag upward, leading edge (top) is at y=-160.
        // It HAS crossed the center of target (y=-150).
        RecyclerView.ViewHolder winner4 = mCallback.chooseDropTarget(mViewHolder, targets, 0, -160);
        assertEquals(mTargetViewHolder, winner4);
    }

    // TODO(crbug.com/562590772): Remove once all surfaces use TabListDataProvider.
    @Test
    public void
            testChooseDropTarget_VerticalDrag_StandaloneTabToGroupLowestTab_SwapsAt25PercentWithoutDataProvider() {
        // Setup currently dragged item (mViewHolder) as a normal standalone tab.
        setItemViewType(mViewHolder, TabProperties.UiType.TAB);
        mPropertyModel.set(TabProperties.TAB_GROUP_ID, null);
        mCallback.onSelectedChanged(mViewHolder, ItemTouchHelper.ACTION_STATE_DRAG);

        // selected view layout.
        mViewHolder.itemView.layout(0, 0, 100, 100);

        // Setup target item as a child tab of a group.
        setItemViewType(mTargetViewHolder, TabProperties.UiType.TAB);
        Token groupId = new Token(1L, 2L);
        mTargetPropertyModel.set(TabProperties.TAB_GROUP_ID, groupId);
        mTargetPropertyModel.set(TabProperties.TAB_ID, 2);
        mTargetViewHolder.itemView.layout(0, -200, 100, -100); // Center is y=-150.

        // Mock TabModel to target the lowest tab.
        when(mTab2.getId()).thenReturn(2);
        when(mTabModel.getTabsInGroup(TabGroupId.fromOptionalToken(groupId)))
                .thenReturn(List.of(mTab1, mTab2)); // last item is target.

        List<RecyclerView.ViewHolder> targets = List.of(mTargetViewHolder);

        // Standard 50% overlap is at y=-150.
        // But for grouping a standalone tab UPWARDS into the lowest tab of a group,
        // the threshold is 25% overlap (bottom quarter).
        // 25% overlap with bottom (-100) and height (100) -> threshold is -125.

        // Scenario 1: Drag upward, leading edge (top) is at -115.
        // Not crossed 25% threshold (-125).
        RecyclerView.ViewHolder winner1 = mCallback.chooseDropTarget(mViewHolder, targets, 0, -115);
        assertNull(winner1);

        // Scenario 2: Drag upward, leading edge (top) is at -135.
        // Crossed 25% threshold (-125).
        RecyclerView.ViewHolder winner2 = mCallback.chooseDropTarget(mViewHolder, targets, 0, -135);
        assertEquals(mTargetViewHolder, winner2);
    }

    @Test
    public void testChooseDropTarget_VerticalDrag_GroupLowestTab_SwapsAt25Percent() {
        VerticalTabListItemTouchHelperCallback callback = createCallback(mDataProvider);
        setItemViewType(mViewHolder, TabProperties.UiType.TAB);
        mPropertyModel.set(TabProperties.TAB_GROUP_ID, null);
        when(mDataProvider.getTabModelForTabId(1)).thenReturn(mTabModel);
        callback.onSelectedChanged(mViewHolder, ItemTouchHelper.ACTION_STATE_DRAG);
        mViewHolder.itemView.layout(
                /* left= */ 0, /* top= */ 0, /* right= */ 100, /* bottom= */ 100);

        setItemViewType(mTargetViewHolder, TabProperties.UiType.TAB);
        Token groupId = new Token(1L, 2L);
        mTargetPropertyModel.set(TabProperties.TAB_GROUP_ID, groupId);
        mTargetPropertyModel.set(TabProperties.TAB_ID, 2);
        mTargetViewHolder.itemView.layout(
                /* left= */ 0, /* top= */ -200, /* right= */ 100, /* bottom= */ -100);

        // Provider says mTab2 is the lowest tab while TabModel says mTab1 is lowest.
        when(mTab1.getId()).thenReturn(1);
        when(mTab2.getId()).thenReturn(2);
        when(mDataProvider.getTabsInGroup(TabGroupId.fromRawToken(groupId)))
                .thenReturn(List.of(mTab1, mTab2));
        when(mTabModel.getTabsInGroup(TabGroupId.fromRawToken(groupId)))
                .thenReturn(List.of(mTab2, mTab1));

        List<RecyclerView.ViewHolder> targets = List.of(mTargetViewHolder);

        assertNull(
                callback.chooseDropTarget(mViewHolder, targets, /* curX= */ 0, /* curY= */ -115));
        assertEquals(
                mTargetViewHolder,
                callback.chooseDropTarget(mViewHolder, targets, /* curX= */ 0, /* curY= */ -135));
    }

    @Test
    public void testHasDragEscapedBounds_GroupHeader() {
        setItemViewType(mViewHolder, TabProperties.UiType.TAB_GROUP);
        assertFalse(mCallback.hasDragEscapedBounds(mRecyclerView, mViewHolder, 0, 0, 0, 0));
    }

    @Test
    public void testHasDragEscapedBounds_StandaloneTab() {
        setItemViewType(mViewHolder, TabProperties.UiType.TAB);
        mPropertyModel.set(TabProperties.TAB_GROUP_ID, null);
        assertFalse(mCallback.hasDragEscapedBounds(mRecyclerView, mViewHolder, 0, 0, 0, 0));
    }

    @Test
    public void testHasDragEscapedBounds_SolitaryChild() {
        setItemViewType(mViewHolder, TabProperties.UiType.TAB);
        Token groupId = new Token(1L, 2L);
        mPropertyModel.set(TabProperties.TAB_GROUP_ID, groupId);
        mPropertyModel.set(TabProperties.TAB_ID, 1);

        when(mTab1.getTabGroupId()).thenReturn(TabGroupId.fromOptionalToken(groupId));
        when(mTabModel.getTabById(1)).thenReturn(mTab1);
        when(mTabModel.getTabsInGroup(TabGroupId.fromOptionalToken(groupId)))
                .thenReturn(List.of(mTab1));

        assertFalse(mCallback.hasDragEscapedBounds(mRecyclerView, mViewHolder, 0, 0, 0, 0));
    }

    // TODO(crbug.com/562590772): Remove once all surfaces use TabListDataProvider.
    @Test
    public void testHasDragEscapedBounds_FirstChild_DragUp_ThresholdMetWithoutDataProvider() {
        setItemViewType(mViewHolder, TabProperties.UiType.TAB);
        Token groupId = new Token(1L, 2L);
        mPropertyModel.set(TabProperties.TAB_GROUP_ID, groupId);
        mPropertyModel.set(TabProperties.TAB_ID, 1);

        when(mTab1.getId()).thenReturn(1);
        when(mTab2.getId()).thenReturn(2);
        when(mTab1.getTabGroupId()).thenReturn(TabGroupId.fromOptionalToken(groupId));
        when(mTab2.getTabGroupId()).thenReturn(TabGroupId.fromOptionalToken(groupId));
        when(mTabModel.getTabById(1)).thenReturn(mTab1);
        when(mTabModel.getTabsInGroup(TabGroupId.fromOptionalToken(groupId)))
                .thenReturn(List.of(mTab1, mTab2));

        mViewHolder.itemView.layout(0, 200, 100, 300);

        // Threshold is top - height/2 = 200 - 50 = 150.
        // y < 150 -> return true.
        assertTrue(mCallback.hasDragEscapedBounds(mRecyclerView, mViewHolder, 0, 140, 0, -10));
        verify(mTabUngrouper).ungroupTabs(List.of(mTab1), false, false);
    }

    @Test
    public void testHasDragEscapedBounds_FirstChild_DragUp_UngroupsAtThreshold() {
        VerticalTabListItemTouchHelperCallback callback = createCallback(mDataProvider);
        setItemViewType(mViewHolder, TabProperties.UiType.TAB);
        Token groupId = new Token(1L, 2L);
        mPropertyModel.set(TabProperties.TAB_GROUP_ID, groupId);
        mPropertyModel.set(TabProperties.TAB_ID, 1);

        when(mTab1.getId()).thenReturn(1);
        when(mTab2.getId()).thenReturn(2);
        // Provider returns 2 group tabs while TabModel returns 1 tab.
        when(mDataProvider.getTabModelForTabId(1)).thenReturn(mTabModel);
        when(mDataProvider.getTabsInGroup(TabGroupId.fromRawToken(groupId)))
                .thenReturn(List.of(mTab1, mTab2));
        when(mTabModel.getTabsInGroup(TabGroupId.fromRawToken(groupId))).thenReturn(List.of(mTab1));

        mViewHolder.itemView.layout(
                /* left= */ 0, /* top= */ 200, /* right= */ 100, /* bottom= */ 300);

        assertTrue(
                callback.hasDragEscapedBounds(
                        mRecyclerView,
                        mViewHolder,
                        /* x= */ 0,
                        /* y= */ 140,
                        /* dx= */ 0,
                        /* dy= */ -10));
        verify(mTabUngrouper)
                .ungroupTabs(List.of(mTab1), /* trailing= */ false, /* allowDialog= */ false);
    }

    @Test
    public void testHasDragEscapedBounds_FirstChild_DragUp_ThresholdNotMet() {
        setItemViewType(mViewHolder, TabProperties.UiType.TAB);
        Token groupId = new Token(1L, 2L);
        mPropertyModel.set(TabProperties.TAB_GROUP_ID, groupId);
        mPropertyModel.set(TabProperties.TAB_ID, 1);

        when(mTab1.getId()).thenReturn(1);
        when(mTab2.getId()).thenReturn(2);
        when(mTab1.getTabGroupId()).thenReturn(TabGroupId.fromOptionalToken(groupId));
        when(mTab2.getTabGroupId()).thenReturn(TabGroupId.fromOptionalToken(groupId));
        when(mTabModel.getTabById(1)).thenReturn(mTab1);
        when(mTabModel.getTabsInGroup(TabGroupId.fromOptionalToken(groupId)))
                .thenReturn(List.of(mTab1, mTab2));

        mViewHolder.itemView.layout(0, 200, 100, 300);

        // Threshold is 150, y = 160 is not < 150.
        assertFalse(mCallback.hasDragEscapedBounds(mRecyclerView, mViewHolder, 0, 160, 0, -10));
    }

    @Test
    public void testHasDragEscapedBounds_LastChild_DragDown_ThresholdMet() {
        setItemViewType(mViewHolder, TabProperties.UiType.TAB);
        Token groupId = new Token(1L, 2L);
        mPropertyModel.set(TabProperties.TAB_GROUP_ID, groupId);
        mPropertyModel.set(TabProperties.TAB_ID, 2);

        when(mTab1.getId()).thenReturn(1);
        when(mTab2.getId()).thenReturn(2);
        when(mTab1.getTabGroupId()).thenReturn(TabGroupId.fromOptionalToken(groupId));
        when(mTab2.getTabGroupId()).thenReturn(TabGroupId.fromOptionalToken(groupId));
        when(mTabModel.getTabById(2)).thenReturn(mTab2);
        when(mTabModel.getTabsInGroup(TabGroupId.fromOptionalToken(groupId)))
                .thenReturn(List.of(mTab1, mTab2)); // tab2 is last.

        mViewHolder.itemView.layout(0, 200, 100, 300);

        // Threshold is top + height/4 = 200 + 25 = 225.
        // y > 225 -> return true.
        assertTrue(mCallback.hasDragEscapedBounds(mRecyclerView, mViewHolder, 0, 230, 0, 10));
        verify(mTabUngrouper).ungroupTabs(List.of(mTab2), true, false);
    }

    @Test
    public void testHasDragEscapedBounds_MiddleChild_DragUpOrDown() {
        setItemViewType(mViewHolder, TabProperties.UiType.TAB);
        Token groupId = new Token(1L, 2L);
        mPropertyModel.set(TabProperties.TAB_GROUP_ID, groupId);
        mPropertyModel.set(TabProperties.TAB_ID, 2);

        when(mTab1.getId()).thenReturn(1);
        when(mTab2.getId()).thenReturn(2);
        when(mTab3.getId()).thenReturn(3);
        when(mTab1.getTabGroupId()).thenReturn(TabGroupId.fromOptionalToken(groupId));
        when(mTab2.getTabGroupId()).thenReturn(TabGroupId.fromOptionalToken(groupId));
        when(mTab3.getTabGroupId()).thenReturn(TabGroupId.fromOptionalToken(groupId));
        when(mTabModel.getTabById(2)).thenReturn(mTab2);
        when(mTabModel.getTabsInGroup(TabGroupId.fromOptionalToken(groupId)))
                .thenReturn(List.of(mTab1, mTab2, mTab3)); // tab2 is middle.

        mViewHolder.itemView.layout(0, 200, 100, 300);

        // Middle child should never escape bounds.
        assertFalse(
                mCallback.hasDragEscapedBounds(mRecyclerView, mViewHolder, 0, 0, 0, -50)); // up.
        assertFalse(
                mCallback.hasDragEscapedBounds(
                        mRecyclerView, mViewHolder, 0, 1000, 0, 50)); // down.
    }

    @Test
    public void testOnChildDraw_TriggersOnDragOutListener() {
        mCallback.setOnDragOutListener(mOnDragOutListener);

        mCallback.setDragStartX(100f);

        // Dragged outside bounds (left).
        // cursorX = 100 + (-110) = -10 < 0.
        mCallback.onChildDraw(
                mCanvas,
                mRecyclerView,
                mViewHolder,
                -110f,
                0f,
                ItemTouchHelper.ACTION_STATE_DRAG,
                true);
        verify(mOnDragOutListener).onDragOut(mViewHolder, -110f, 0f);

        // Dragged outside bounds (right).
        // cursorX = 100 + 110 = 210 > 200.
        mCallback.onChildDraw(
                mCanvas,
                mRecyclerView,
                mViewHolder,
                110f,
                0f,
                ItemTouchHelper.ACTION_STATE_DRAG,
                true);
        verify(mOnDragOutListener).onDragOut(mViewHolder, 110f, 0f);

        // Dragged within bounds (no additional trigger).
        // cursorX = 100 + 50 = 150 (between 0 and 200).
        mCallback.onChildDraw(
                mCanvas,
                mRecyclerView,
                mViewHolder,
                50f,
                0f,
                ItemTouchHelper.ACTION_STATE_DRAG,
                true);
        verify(mOnDragOutListener, Mockito.times(2))
                .onDragOut(Mockito.any(), Mockito.anyFloat(), Mockito.anyFloat());
    }

    @Test
    public void testOnChildDraw_ClampsVerticalDisplacement() {
        mRecyclerView.setPadding(8, 10, 0, 20);
        mRecyclerView.getLayoutParams().height = 500;
        mRecyclerView.requestLayout();
        RobolectricUtil.runAllBackgroundAndUi();

        mItemView.layout(16, 100, 116, 180);

        // topLimitDy = 10 - 100 = -90.
        // bottomLimitDy = 500 - 20 - 180 = 300.

        // 1. Drag too far up (dY = -150). Should clamp to topLimitDy (-90).
        mCallback.onChildDraw(
                mCanvas,
                mRecyclerView,
                mViewHolder,
                0f,
                -150f,
                ItemTouchHelper.ACTION_STATE_DRAG,
                true);
        assertEquals(-90f, mPropertyModel.get(TabProperties.DRAGGING_Y), 0.01f);
        assertEquals(-90f, mItemView.getTranslationY(), 0.01f);

        // 2. Drag too far down (dY = 400). Should clamp to bottomLimitDy (300).
        mCallback.onChildDraw(
                mCanvas,
                mRecyclerView,
                mViewHolder,
                0f,
                400f,
                ItemTouchHelper.ACTION_STATE_DRAG,
                true);
        assertEquals(300f, mPropertyModel.get(TabProperties.DRAGGING_Y), 0.01f);
        assertEquals(300f, mItemView.getTranslationY(), 0.01f);

        // 3. Drag within bounds (dY = 50). Should not clamp.
        mCallback.onChildDraw(
                mCanvas,
                mRecyclerView,
                mViewHolder,
                0f,
                50f,
                ItemTouchHelper.ACTION_STATE_DRAG,
                true);
        assertEquals(50f, mPropertyModel.get(TabProperties.DRAGGING_Y), 0.01f);
        assertEquals(50f, mItemView.getTranslationY(), 0.01f);
    }

    @Test
    public void testOnChildDraw_ClampsHorizontalDisplacement_PinnedTab() {
        // Set the tab as pinned.
        mPropertyModel.set(TabProperties.IS_PINNED, true);

        mRecyclerView.setPadding(8, 0, 12, 0);
        mItemView.layout(16, 0, 150, 50);
        // leftLimitDx = 8 - 16 = -8.
        // rightLimitDx = 200 - 12 - 150 = 38.

        // 1. Drag too far left (dX = -15). Should clamp to leftLimitDx (-8).
        mCallback.onChildDraw(
                mCanvas,
                mRecyclerView,
                mViewHolder,
                -15f,
                0f,
                ItemTouchHelper.ACTION_STATE_DRAG,
                true);
        assertEquals(-8f, mItemView.getTranslationX(), 0.01f);

        // 2. Drag too far right (dX = 60). Should clamp to rightLimitDx (38).
        mCallback.onChildDraw(
                mCanvas,
                mRecyclerView,
                mViewHolder,
                60f,
                0f,
                ItemTouchHelper.ACTION_STATE_DRAG,
                true);
        assertEquals(38f, mItemView.getTranslationX(), 0.01f);

        // 3. Drag within bounds (dX = 20). Should not clamp.
        mCallback.onChildDraw(
                mCanvas,
                mRecyclerView,
                mViewHolder,
                20f,
                0f,
                ItemTouchHelper.ACTION_STATE_DRAG,
                true);
        assertEquals(20f, mItemView.getTranslationX(), 0.01f);
    }

    @Test
    public void testOnChildDraw_LocksHorizontalDisplacement_RegularTab() {
        // Regular tab should always lock translationX to 0f, regardless of dX.
        mPropertyModel.set(TabProperties.IS_PINNED, false);

        mRecyclerView.setPadding(8, 0, 0, 0);
        mItemView.layout(16, 0, 150, 50);
        // leftLimitDx = 8 - 16 = -8.

        // 1. Drag left (dX = -15). Should be locked to 0f.
        mItemView.setTranslationX(10f);
        mCallback.onChildDraw(
                mCanvas,
                mRecyclerView,
                mViewHolder,
                -15f,
                0f,
                ItemTouchHelper.ACTION_STATE_DRAG,
                true);
        assertEquals(0f, mItemView.getTranslationX(), 0.01f);

        // 2. Drag right (dX = 30). Should also be locked to 0f.
        mItemView.setTranslationX(10f);
        mCallback.onChildDraw(
                mCanvas,
                mRecyclerView,
                mViewHolder,
                30f,
                0f,
                ItemTouchHelper.ACTION_STATE_DRAG,
                true);
        assertEquals(0f, mItemView.getTranslationX(), 0.01f);
    }

    // ============================================================================================
    // Private Helpers.
    // ============================================================================================

    private SimpleRecyclerViewAdapter.ViewHolder createChildViewHolder(
            View view, int tabId, Token groupId) {
        SimpleRecyclerViewAdapter.ViewHolder viewHolder =
                new SimpleRecyclerViewAdapter.ViewHolder(view, /* binder= */ null);
        PropertyModel model = new PropertyModel.Builder(TabProperties.ALL_KEYS_TAB_GRID).build();
        if (tabId != TabModel.INVALID_TAB_INDEX) {
            model.set(TabProperties.TAB_ID, tabId);
        }
        if (groupId != null) {
            model.set(TabProperties.TAB_GROUP_ID, groupId);
        }
        viewHolder.model = model;
        return viewHolder;
    }

    private void attachRecyclerViewChildren(SimpleRecyclerViewAdapter.ViewHolder... viewHolders) {
        mockRecyclerViewChildren(viewHolders);
    }

    private void setupDragGroupHeaderState() {
        Token groupId = new Token(1L, 2L);
        setBindingAdapterPosition(mViewHolder, 0);
        setItemViewType(mViewHolder, TabProperties.UiType.TAB_GROUP);
        mPropertyModel.set(TabProperties.TAB_GROUP_HEADER_ID, groupId);

        when(mTab1.getId()).thenReturn(1);
        when(mTab2.getId()).thenReturn(2);

        when(mTabModel.getTabsInGroup(TabGroupId.fromOptionalToken(groupId)))
                .thenReturn(List.of(mTab1, mTab2));

        // Setup mModel indices.
        when(mTabModel.indexOf(mTab1)).thenReturn(0);
        when(mTabModel.indexOf(mTab2)).thenReturn(1);
        // Current active tab index (mTab3 is active, outside this group).
        when(mTabModel.index()).thenReturn(1);
        when(mTabModel.getTabAt(1)).thenReturn(mTab3);

        // mModel already has mTargetPropertyModel with TAB_ID=2 from setUp().
        mCallback.onSelectedChanged(mViewHolder, ItemTouchHelper.ACTION_STATE_DRAG);
    }

    private MotionEvent createMouseEvent(int action, float x, float y) {
        return createMouseEvent(action, x, y, MotionEvent.BUTTON_PRIMARY);
    }

    private MotionEvent createMouseEvent(int action, float x, float y, int buttonState) {
        long time = 1000L;
        MotionEvent.PointerProperties[] properties = new MotionEvent.PointerProperties[1];
        properties[0] = new MotionEvent.PointerProperties();
        properties[0].id = 0;
        properties[0].toolType = MotionEvent.TOOL_TYPE_MOUSE;

        MotionEvent.PointerCoords[] coords = new MotionEvent.PointerCoords[1];
        coords[0] = new MotionEvent.PointerCoords();
        coords[0].x = x;
        coords[0].y = y;
        coords[0].pressure = 1.0f;
        coords[0].size = 1.0f;

        MotionEvent event =
                MotionEvent.obtain(
                        /* downTime= */ time,
                        /* eventTime= */ time,
                        /* action= */ action,
                        /* pointerCount= */ 1,
                        /* pointerProperties= */ properties,
                        /* pointerCoords= */ coords,
                        /* metaState= */ 0,
                        /* buttonState= */ buttonState,
                        /* xPrecision= */ 1.0f,
                        /* yPrecision= */ 1.0f,
                        /* deviceId= */ 0,
                        /* edgeFlags= */ 0,
                        /* source= */ InputDevice.SOURCE_MOUSE,
                        /* flags= */ 0);
        return event;
    }

    // TODO(crbug.com/562590772): Remove once all surfaces use TabListDataProvider.
    @Test
    public void testDragDropResult_AbortedWithoutDataProvider() {
        var histogramWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Android.VerticalTabs.DragDropResult",
                        VerticalTabListItemTouchHelperCallback.DragDropResult.ABORTED_NO_CHANGE);

        mPropertyModel.set(TabProperties.TAB_ID, 1);
        when(mTabModel.getTabById(1)).thenReturn(mTab1);
        when(mTabModel.indexOf(mTab1)).thenReturn(0);

        mCallback.onSelectedChanged(mViewHolder, ItemTouchHelper.ACTION_STATE_DRAG);
        mCallback.clearView(mRecyclerView, mViewHolder);

        histogramWatcher.assertExpected();
    }

    @Test
    public void testDragDropResult_SingleTab_SelectsAndRecordsAborted() {
        var histogramWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Android.VerticalTabs.DragDropResult",
                        VerticalTabListItemTouchHelperCallback.DragDropResult.ABORTED_NO_CHANGE);

        VerticalTabListItemTouchHelperCallback callback = createCallback(mDataProvider);
        mPropertyModel.set(TabProperties.TAB_ID, 1);
        when(mDataProvider.getTabModelForTabId(1)).thenReturn(mTabModel);
        when(mDataProvider.getTabById(1)).thenReturn(mTab1);
        when(mTabModel.getTabById(1)).thenReturn(null);
        when(mTabModel.indexOf(mTab1)).thenReturn(3);
        when(mTabModel.index()).thenReturn(2);

        callback.onSelectedChanged(mViewHolder, ItemTouchHelper.ACTION_STATE_DRAG);
        verify(mTabModel).setIndex(3, TabSelectionType.FROM_DRAG);

        callback.clearView(mRecyclerView, mViewHolder);

        histogramWatcher.assertExpected();
    }

    @Test
    public void testDragDropResult_AbortedByEsc() {
        var histogramWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Android.VerticalTabs.DragDropResult",
                        VerticalTabListItemTouchHelperCallback.DragDropResult.ABORTED_BY_ESC);

        mPropertyModel.set(TabProperties.TAB_ID, 1);
        when(mTabModel.getTabById(1)).thenReturn(mTab1);
        when(mTabModel.indexOf(mTab1)).thenReturn(0);

        mCallback.onSelectedChanged(mViewHolder, ItemTouchHelper.ACTION_STATE_DRAG);
        mCallback.markDragAbortedByEsc();
        mCallback.clearView(mRecyclerView, mViewHolder);

        histogramWatcher.assertExpected();
    }

    @Test
    public void testDragDropResult_GroupHeader_AbortedByEsc() {
        var histogramWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Android.VerticalTabs.DragDropResult",
                        VerticalTabListItemTouchHelperCallback.DragDropResult.ABORTED_BY_ESC);

        setupDragGroupHeaderState();
        mCallback.markDragAbortedByEsc();
        mCallback.clearView(mRecyclerView, mViewHolder);

        histogramWatcher.assertExpected();
    }

    @Test
    public void testClearView_AbortedByEsc_RevertsTab() {
        var histogramWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Android.VerticalTabs.DragDropResult",
                        VerticalTabListItemTouchHelperCallback.DragDropResult.ABORTED_BY_ESC);

        VerticalTabListItemTouchHelperCallback callback = createCallback(mDataProvider);
        mPropertyModel.set(TabProperties.TAB_ID, 1);
        when(mDataProvider.getTabModelForTabId(1)).thenReturn(mTabModel);
        when(mDataProvider.getTabById(1)).thenReturn(mTab1);
        when(mTabModel.indexOf(mTab1)).thenReturn(3);
        when(mTabModel.index()).thenReturn(3);

        callback.onSelectedChanged(mViewHolder, ItemTouchHelper.ACTION_STATE_DRAG);
        callback.markDragAbortedByEsc();
        callback.clearView(mRecyclerView, mViewHolder);

        verify(mTabModel).moveTab(1, 3);
        histogramWatcher.assertExpected();
    }

    @Test
    public void testClearView_AbortedByEsc_RevertsGroupHeader() {
        var histogramWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Android.VerticalTabs.DragDropResult",
                        VerticalTabListItemTouchHelperCallback.DragDropResult.ABORTED_BY_ESC);

        VerticalTabListItemTouchHelperCallback callback = createCallback(mDataProvider);
        Token groupId = new Token(1L, 2L);
        setBindingAdapterPosition(mViewHolder, 0);
        setItemViewType(mViewHolder, TabProperties.UiType.TAB_GROUP);
        mPropertyModel.set(TabProperties.TAB_GROUP_HEADER_ID, groupId);
        mPropertyModel.set(TabProperties.IS_COLLAPSED, true);

        when(mDataProvider.getTabModelForTabGroupId(TabGroupId.fromRawToken(groupId)))
                .thenReturn(mTabModel);
        when(mDataProvider.getTabsInGroup(TabGroupId.fromRawToken(groupId)))
                .thenReturn(List.of(mTab1, mTab2));
        when(mTabModel.indexOf(mTab1)).thenReturn(2);

        callback.onSelectedChanged(mViewHolder, ItemTouchHelper.ACTION_STATE_DRAG);
        callback.markDragAbortedByEsc();
        callback.clearView(mRecyclerView, mViewHolder);

        verify(mTabModel).moveGroupToIndex(TabGroupId.fromRawToken(groupId), 2);
        histogramWatcher.assertExpected();
    }

    @Test
    public void testDragDropResult_Reordered() {
        var histogramWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Android.VerticalTabs.DragDropResult",
                        VerticalTabListItemTouchHelperCallback.DragDropResult.REORDERED);

        mPropertyModel.set(TabProperties.TAB_ID, 1);
        mTargetPropertyModel.set(TabProperties.TAB_ID, 2);
        when(mTab1.getIsPinned()).thenReturn(false);
        when(mTab2.getIsPinned()).thenReturn(false);
        when(mTabModel.getTabById(1)).thenReturn(mTab1);
        when(mTabModel.getTabById(2)).thenReturn(mTab2);
        when(mTabModel.indexOf(mTab1)).thenReturn(0);
        when(mTabModel.indexOf(mTab2)).thenReturn(5);
        when(mTabModel.findFirstNonPinnedTabIndex()).thenReturn(0);

        mCallback.onSelectedChanged(mViewHolder, ItemTouchHelper.ACTION_STATE_DRAG);
        mCallback.onMove(mRecyclerView, mViewHolder, mTargetViewHolder);
        when(mTabModel.indexOf(mTab1)).thenReturn(5);
        mCallback.clearView(mRecyclerView, mViewHolder);

        histogramWatcher.assertExpected();
    }

    @Test
    public void testDragDropResult_ReorderedBackToStart_Aborted() {
        var histogramWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Android.VerticalTabs.DragDropResult",
                        VerticalTabListItemTouchHelperCallback.DragDropResult.ABORTED_NO_CHANGE);

        mPropertyModel.set(TabProperties.TAB_ID, 1);
        mTargetPropertyModel.set(TabProperties.TAB_ID, 2);
        when(mTab1.getIsPinned()).thenReturn(false);
        when(mTab2.getIsPinned()).thenReturn(false);
        when(mTabModel.getTabById(1)).thenReturn(mTab1);
        when(mTabModel.getTabById(2)).thenReturn(mTab2);
        when(mTabModel.indexOf(mTab1)).thenReturn(0);
        when(mTabModel.indexOf(mTab2)).thenReturn(1);
        when(mTabModel.findFirstNonPinnedTabIndex()).thenReturn(0);

        mCallback.onSelectedChanged(mViewHolder, ItemTouchHelper.ACTION_STATE_DRAG);
        mCallback.onMove(mRecyclerView, mViewHolder, mTargetViewHolder);

        // Tab was moved back to original index 0 before drop.
        when(mTabModel.indexOf(mTab1)).thenReturn(0);
        mCallback.clearView(mRecyclerView, mViewHolder);

        histogramWatcher.assertExpected();
    }

    // TODO(crbug.com/562590772): Remove once all surfaces use TabListDataProvider.
    @Test
    public void testDragDropResult_GroupHeader_ReorderedWithoutDataProvider() {
        var histogramWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Android.VerticalTabs.DragDropResult",
                        VerticalTabListItemTouchHelperCallback.DragDropResult.REORDERED);

        setupDragGroupHeaderState();
        when(mTabModel.indexOf(mTab1)).thenReturn(5);
        mCallback.clearView(mRecyclerView, mViewHolder);

        histogramWatcher.assertExpected();
    }

    @Test
    public void testDragDropResult_GroupHeader_Aborted() {
        var histogramWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Android.VerticalTabs.DragDropResult",
                        VerticalTabListItemTouchHelperCallback.DragDropResult.ABORTED_NO_CHANGE);

        setupDragGroupHeaderState();
        mCallback.clearView(mRecyclerView, mViewHolder);

        histogramWatcher.assertExpected();
    }

    // TODO(crbug.com/562590772): Remove once all surfaces use TabListDataProvider.
    @Test
    public void testDragDropResult_GroupHeader_DraggedOutWithoutDataProvider() {
        var histogramWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Android.VerticalTabs.DragDropResult",
                        VerticalTabListItemTouchHelperCallback.DragDropResult.DRAGGED_OUT);

        setupDragGroupHeaderState();
        when(mTabModel.getTabsInGroup(any())).thenReturn(Collections.emptyList());
        mCallback.clearView(mRecyclerView, mViewHolder);

        histogramWatcher.assertExpected();
    }

    @Test
    public void testDragDropResult_GroupHeader_MovesToNewIndex() {
        var histogramWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Android.VerticalTabs.DragDropResult",
                        VerticalTabListItemTouchHelperCallback.DragDropResult.REORDERED);

        VerticalTabListItemTouchHelperCallback callback = createCallback(mDataProvider);
        Token groupId = new Token(1L, 2L);
        setBindingAdapterPosition(mViewHolder, 0);
        setItemViewType(mViewHolder, TabProperties.UiType.TAB_GROUP);
        mPropertyModel.set(TabProperties.TAB_GROUP_HEADER_ID, groupId);
        mPropertyModel.set(TabProperties.IS_COLLAPSED, true);

        when(mTab1.getId()).thenReturn(1);
        when(mTab2.getId()).thenReturn(2);
        when(mDataProvider.getTabsInGroup(TabGroupId.fromRawToken(groupId)))
                .thenReturn(List.of(mTab1, mTab2));
        when(mDataProvider.getTabModelForTabGroupId(TabGroupId.fromRawToken(groupId)))
                .thenReturn(mTabModel);
        when(mTabModel.getTabsInGroup(any())).thenReturn(Collections.emptyList());
        when(mTabModel.indexOf(mTab1)).thenReturn(0);

        callback.onSelectedChanged(mViewHolder, ItemTouchHelper.ACTION_STATE_DRAG);
        when(mTabModel.indexOf(mTab1)).thenReturn(5);
        callback.clearView(mRecyclerView, mViewHolder);

        histogramWatcher.assertExpected();
    }

    @Test
    public void testDragDropResult_GroupHeader_DraggedOut_NullModel() {
        var histogramWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Android.VerticalTabs.DragDropResult",
                        VerticalTabListItemTouchHelperCallback.DragDropResult.DRAGGED_OUT);

        VerticalTabListItemTouchHelperCallback callback = createCallback(mDataProvider);
        Token groupId = new Token(1L, 2L);
        setBindingAdapterPosition(mViewHolder, 0);
        setItemViewType(mViewHolder, TabProperties.UiType.TAB_GROUP);
        mPropertyModel.set(TabProperties.TAB_GROUP_HEADER_ID, groupId);
        mPropertyModel.set(TabProperties.IS_COLLAPSED, true);

        TabGroupId tabGroupId = TabGroupId.fromRawToken(groupId);
        when(mDataProvider.getTabsInGroup(tabGroupId)).thenReturn(List.of(mTab1, mTab2));
        when(mDataProvider.getTabModelForTabGroupId(tabGroupId)).thenReturn(mTabModel);
        when(mTabModel.indexOf(mTab1)).thenReturn(0);

        callback.onSelectedChanged(mViewHolder, ItemTouchHelper.ACTION_STATE_DRAG);
        when(mDataProvider.getTabsInGroup(tabGroupId)).thenReturn(Collections.emptyList());
        when(mDataProvider.getTabModelForTabGroupId(tabGroupId)).thenReturn(null);
        callback.clearView(mRecyclerView, mViewHolder);

        histogramWatcher.assertExpected();
    }

    @Test
    public void testOnMove_GroupHeaderWithoutTabId_StaysBelowPinnedTabs() {
        // Groups are never pinned, so a moved group stays at or after the first non-pinned index.
        Token groupId = new Token(1L, 2L);
        mPropertyModel.set(TabProperties.TAB_ID, Tab.INVALID_TAB_ID);
        mPropertyModel.set(TabProperties.TAB_GROUP_HEADER_ID, groupId);
        setItemViewType(mViewHolder, TabProperties.UiType.TAB_GROUP);
        mTargetPropertyModel.set(TabProperties.TAB_ID, 1);
        mTargetPropertyModel.set(TabProperties.TAB_GROUP_ID, null);
        mTargetPropertyModel.set(TabProperties.TAB_GROUP_HEADER_ID, null);
        setItemViewType(mTargetViewHolder, TabProperties.UiType.TAB);
        when(mTabModel.getTabById(1)).thenReturn(mTab1);
        when(mTabModel.indexOf(mTab1)).thenReturn(0);
        when(mTabModel.findFirstNonPinnedTabIndex()).thenReturn(1);
        setBindingAdapterPosition(mTargetViewHolder, 0);
        setBindingAdapterPosition(mViewHolder, 1);

        assertTrue(mCallback.onMove(mRecyclerView, mViewHolder, mTargetViewHolder));

        verify(mTabModel).moveGroupToIndex(TabGroupId.fromRawToken(groupId), 1);
    }

    @Test
    public void testDragDropResult_Grouped() {
        var histogramWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Android.VerticalTabs.DragDropResult",
                        VerticalTabListItemTouchHelperCallback.DragDropResult.GROUPED);

        mPropertyModel.set(TabProperties.TAB_ID, 1);
        mPropertyModel.set(TabProperties.TAB_GROUP_ID, null);
        setItemViewType(mViewHolder, TabProperties.UiType.TAB);
        mTargetPropertyModel.set(TabProperties.TAB_ID, 2);
        Token destGroupId = new Token(1L, 2L);
        mTargetPropertyModel.set(TabProperties.TAB_GROUP_HEADER_ID, destGroupId);
        setItemViewType(mTargetViewHolder, TabProperties.UiType.TAB_GROUP);
        when(mTabModel.getTabById(1)).thenReturn(mTab1);
        when(mTabModel.getTabById(2)).thenReturn(mTab2);
        when(mTabModel.indexOf(mTab1)).thenReturn(0);
        setBindingAdapterPosition(mViewHolder, 0);
        setBindingAdapterPosition(mTargetViewHolder, 1);

        mCallback.onSelectedChanged(mViewHolder, ItemTouchHelper.ACTION_STATE_DRAG);
        mCallback.onMove(mRecyclerView, mViewHolder, mTargetViewHolder);
        when(mTab1.getTabGroupId()).thenReturn(TabGroupId.fromOptionalToken(destGroupId));
        mCallback.clearView(mRecyclerView, mViewHolder);

        histogramWatcher.assertExpected();
    }

    @Test
    public void testDragDropResult_Ungrouped() {
        var histogramWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Android.VerticalTabs.DragDropResult",
                        VerticalTabListItemTouchHelperCallback.DragDropResult.UNGROUPED);

        setItemViewType(mViewHolder, TabProperties.UiType.TAB);
        Token groupId = new Token(1L, 2L);
        mPropertyModel.set(TabProperties.TAB_GROUP_ID, groupId);
        mPropertyModel.set(TabProperties.TAB_ID, 1);
        when(mTab1.getId()).thenReturn(1);
        when(mTab2.getId()).thenReturn(2);
        when(mTab1.getTabGroupId()).thenReturn(TabGroupId.fromOptionalToken(groupId));
        when(mTab2.getTabGroupId()).thenReturn(TabGroupId.fromOptionalToken(groupId));
        when(mTabModel.getTabById(1)).thenReturn(mTab1);
        when(mTabModel.indexOf(mTab1)).thenReturn(1);
        when(mTabModel.getTabsInGroup(TabGroupId.fromOptionalToken(groupId)))
                .thenReturn(List.of(mTab1, mTab2));
        mViewHolder.itemView.layout(0, 200, 100, 300);

        mCallback.onSelectedChanged(mViewHolder, ItemTouchHelper.ACTION_STATE_DRAG);
        assertTrue(mCallback.hasDragEscapedBounds(mRecyclerView, mViewHolder, 0, 140, 0, -10));
        when(mTab1.getTabGroupId()).thenReturn(null);
        mCallback.clearView(mRecyclerView, mViewHolder);

        histogramWatcher.assertExpected();
    }

    @Test
    public void testDragDropTimeToUngroup_RecordedWhenUngroupedAfterGroup() {
        var timeToUngroupWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Android.VerticalTabs.DragDropTimeToUngroup");

        // 1. Group Tab 1.
        mPropertyModel.set(TabProperties.TAB_ID, 1);
        mPropertyModel.set(TabProperties.TAB_GROUP_ID, null);
        setItemViewType(mViewHolder, TabProperties.UiType.TAB);
        mTargetPropertyModel.set(TabProperties.TAB_ID, 2);
        Token destGroupId = new Token(1L, 2L);
        mTargetPropertyModel.set(TabProperties.TAB_GROUP_HEADER_ID, destGroupId);
        setItemViewType(mTargetViewHolder, TabProperties.UiType.TAB_GROUP);
        when(mTabModel.getTabById(1)).thenReturn(mTab1);
        when(mTabModel.getTabById(2)).thenReturn(mTab2);
        when(mTabModel.indexOf(mTab1)).thenReturn(0);
        setBindingAdapterPosition(mViewHolder, 0);
        setBindingAdapterPosition(mTargetViewHolder, 1);

        mCallback.onSelectedChanged(mViewHolder, ItemTouchHelper.ACTION_STATE_DRAG);
        mCallback.onMove(mRecyclerView, mViewHolder, mTargetViewHolder);
        when(mTab1.getTabGroupId()).thenReturn(TabGroupId.fromOptionalToken(destGroupId));
        mCallback.clearView(mRecyclerView, mViewHolder);

        // 2. Ungroup Tab 1.
        mPropertyModel.set(TabProperties.TAB_GROUP_ID, destGroupId);
        when(mTab1.getId()).thenReturn(1);
        when(mTab2.getId()).thenReturn(2);
        when(mTab2.getTabGroupId()).thenReturn(TabGroupId.fromOptionalToken(destGroupId));
        when(mTabModel.indexOf(mTab1)).thenReturn(1);
        when(mTabModel.getTabsInGroup(TabGroupId.fromOptionalToken(destGroupId)))
                .thenReturn(List.of(mTab1, mTab2));
        mViewHolder.itemView.layout(0, 200, 100, 300);

        mCallback.onSelectedChanged(mViewHolder, ItemTouchHelper.ACTION_STATE_DRAG);
        assertTrue(mCallback.hasDragEscapedBounds(mRecyclerView, mViewHolder, 0, 140, 0, -10));
        when(mTab1.getTabGroupId()).thenReturn(null);
        mCallback.clearView(mRecyclerView, mViewHolder);

        timeToUngroupWatcher.assertExpected();
    }

    @Test
    public void testDragDropTimeToUngroup_NotRecordedWhenUngroupedWithoutPriorGroup() {
        var timeToUngroupWatcher =
                HistogramWatcher.newBuilder()
                        .expectNoRecords("Android.VerticalTabs.DragDropTimeToUngroup")
                        .build();

        setItemViewType(mViewHolder, TabProperties.UiType.TAB);
        Token groupId = new Token(1L, 2L);
        mPropertyModel.set(TabProperties.TAB_GROUP_ID, groupId);
        mPropertyModel.set(TabProperties.TAB_ID, 1);
        when(mTab1.getId()).thenReturn(1);
        when(mTab2.getId()).thenReturn(2);
        when(mTab1.getTabGroupId()).thenReturn(TabGroupId.fromOptionalToken(groupId));
        when(mTab2.getTabGroupId()).thenReturn(TabGroupId.fromOptionalToken(groupId));
        when(mTabModel.getTabById(1)).thenReturn(mTab1);
        when(mTabModel.indexOf(mTab1)).thenReturn(1);
        when(mTabModel.getTabsInGroup(TabGroupId.fromOptionalToken(groupId)))
                .thenReturn(List.of(mTab1, mTab2));
        mViewHolder.itemView.layout(0, 200, 100, 300);

        mCallback.onSelectedChanged(mViewHolder, ItemTouchHelper.ACTION_STATE_DRAG);
        assertTrue(mCallback.hasDragEscapedBounds(mRecyclerView, mViewHolder, 0, 140, 0, -10));
        when(mTab1.getTabGroupId()).thenReturn(null);
        mCallback.clearView(mRecyclerView, mViewHolder);

        timeToUngroupWatcher.assertExpected();
    }

    @Test
    @Config(shadows = {ShadowSystemClock.class})
    public void testDragDropTimeToUngroup_ExpiredAfter3Minutes_NotRecorded() {
        var timeToUngroupWatcher =
                HistogramWatcher.newBuilder()
                        .expectNoRecords("Android.VerticalTabs.DragDropTimeToUngroup")
                        .build();

        // 1. Group Tab 1.
        mPropertyModel.set(TabProperties.TAB_ID, 1);
        mPropertyModel.set(TabProperties.TAB_GROUP_ID, null);
        setItemViewType(mViewHolder, TabProperties.UiType.TAB);
        mTargetPropertyModel.set(TabProperties.TAB_ID, 2);
        Token destGroupId = new Token(1L, 2L);
        mTargetPropertyModel.set(TabProperties.TAB_GROUP_HEADER_ID, destGroupId);
        setItemViewType(mTargetViewHolder, TabProperties.UiType.TAB_GROUP);
        when(mTabModel.getTabById(1)).thenReturn(mTab1);
        when(mTabModel.getTabById(2)).thenReturn(mTab2);
        when(mTabModel.indexOf(mTab1)).thenReturn(0);
        setBindingAdapterPosition(mViewHolder, 0);
        setBindingAdapterPosition(mTargetViewHolder, 1);

        mCallback.onSelectedChanged(mViewHolder, ItemTouchHelper.ACTION_STATE_DRAG);
        mCallback.onMove(mRecyclerView, mViewHolder, mTargetViewHolder);
        when(mTab1.getTabGroupId()).thenReturn(TabGroupId.fromOptionalToken(destGroupId));
        mCallback.clearView(mRecyclerView, mViewHolder);

        // Advance clock past 3 minutes (e.g. 4 minutes).
        ShadowSystemClock.advanceBy(Duration.ofMinutes(4));

        // 2. Ungroup Tab 1.
        mPropertyModel.set(TabProperties.TAB_GROUP_ID, destGroupId);
        when(mTab1.getId()).thenReturn(1);
        when(mTab2.getId()).thenReturn(2);
        when(mTab2.getTabGroupId()).thenReturn(TabGroupId.fromOptionalToken(destGroupId));
        when(mTabModel.indexOf(mTab1)).thenReturn(1);
        when(mTabModel.getTabsInGroup(TabGroupId.fromOptionalToken(destGroupId)))
                .thenReturn(List.of(mTab1, mTab2));
        mViewHolder.itemView.layout(0, 200, 100, 300);

        mCallback.onSelectedChanged(mViewHolder, ItemTouchHelper.ACTION_STATE_DRAG);
        assertTrue(mCallback.hasDragEscapedBounds(mRecyclerView, mViewHolder, 0, 140, 0, -10));
        when(mTab1.getTabGroupId()).thenReturn(null);
        mCallback.clearView(mRecyclerView, mViewHolder);

        timeToUngroupWatcher.assertExpected();
    }

    @Test
    public void testDragDropResult_DraggedOut() {
        var histogramWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Android.VerticalTabs.DragDropResult",
                        VerticalTabListItemTouchHelperCallback.DragDropResult.DRAGGED_OUT);

        mPropertyModel.set(TabProperties.TAB_ID, 1);
        when(mTabModel.getTabById(1)).thenReturn(mTab1);
        when(mTabModel.indexOf(mTab1)).thenReturn(0);

        mCallback.onSelectedChanged(mViewHolder, ItemTouchHelper.ACTION_STATE_DRAG);
        mCallback.restoreDraggedItem(/* isOSNewWindowDrop= */ true);
        mCallback.clearView(mRecyclerView, mViewHolder);

        histogramWatcher.assertExpected();
    }

    @Test
    public void testDragDropResult_NonTabItem_NoRecord() {
        var histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectNoRecords("Android.VerticalTabs.DragDropResult")
                        .build();

        mCallback.onSelectedChanged(mNonTabViewHolder, ItemTouchHelper.ACTION_STATE_DRAG);
        mCallback.clearView(mRecyclerView, mNonTabViewHolder);

        histogramWatcher.assertExpected();
    }

    @Test
    public void testDragDropResult_ReorderedWithinGroup() {
        var histogramWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Android.VerticalTabs.DragDropResult",
                        VerticalTabListItemTouchHelperCallback.DragDropResult.REORDERED);

        Token groupId = new Token(1L, 2L);
        mPropertyModel.set(TabProperties.TAB_ID, 1);
        mPropertyModel.set(TabProperties.TAB_GROUP_ID, groupId);
        mTargetPropertyModel.set(TabProperties.TAB_ID, 2);
        mTargetPropertyModel.set(TabProperties.TAB_GROUP_ID, groupId);
        setItemViewType(mViewHolder, TabProperties.UiType.TAB);
        setItemViewType(mTargetViewHolder, TabProperties.UiType.TAB);
        when(mTab1.getTabGroupId()).thenReturn(TabGroupId.fromOptionalToken(groupId));
        when(mTab2.getTabGroupId()).thenReturn(TabGroupId.fromOptionalToken(groupId));
        when(mTab1.getIsPinned()).thenReturn(false);
        when(mTab2.getIsPinned()).thenReturn(false);
        when(mTabModel.getTabById(1)).thenReturn(mTab1);
        when(mTabModel.getTabById(2)).thenReturn(mTab2);
        when(mTabModel.indexOf(mTab1)).thenReturn(1);
        when(mTabModel.indexOf(mTab2)).thenReturn(2);
        when(mTabModel.findFirstNonPinnedTabIndex()).thenReturn(0);

        mCallback.onSelectedChanged(mViewHolder, ItemTouchHelper.ACTION_STATE_DRAG);
        mCallback.onMove(mRecyclerView, mViewHolder, mTargetViewHolder);
        when(mTabModel.indexOf(mTab1)).thenReturn(2);
        mCallback.clearView(mRecyclerView, mViewHolder);

        histogramWatcher.assertExpected();
    }

    @Test
    public void testDragDropResult_MovedBetweenGroups_Grouped() {
        var histogramWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Android.VerticalTabs.DragDropResult",
                        VerticalTabListItemTouchHelperCallback.DragDropResult.GROUPED);

        Token sourceGroupId = new Token(1L, 2L);
        Token destGroupId = new Token(3L, 4L);
        mPropertyModel.set(TabProperties.TAB_ID, 1);
        mPropertyModel.set(TabProperties.TAB_GROUP_ID, sourceGroupId);
        setItemViewType(mViewHolder, TabProperties.UiType.TAB);
        mTargetPropertyModel.set(TabProperties.TAB_ID, 2);
        mTargetPropertyModel.set(TabProperties.TAB_GROUP_HEADER_ID, destGroupId);
        setItemViewType(mTargetViewHolder, TabProperties.UiType.TAB_GROUP);
        when(mTab1.getId()).thenReturn(1);
        when(mTab2.getId()).thenReturn(2);
        when(mTab1.getTabGroupId()).thenReturn(TabGroupId.fromOptionalToken(sourceGroupId));
        when(mTabModel.getTabById(1)).thenReturn(mTab1);
        when(mTabModel.getTabById(2)).thenReturn(mTab2);
        when(mTabModel.indexOf(mTab1)).thenReturn(1);
        setBindingAdapterPosition(mViewHolder, 1);
        setBindingAdapterPosition(mTargetViewHolder, 5);

        mCallback.onSelectedChanged(mViewHolder, ItemTouchHelper.ACTION_STATE_DRAG);
        when(mTab1.getTabGroupId()).thenReturn(TabGroupId.fromOptionalToken(destGroupId));
        mCallback.clearView(mRecyclerView, mViewHolder);

        histogramWatcher.assertExpected();
    }

    @Test
    public void testFindLiveViewHolder_Tab() {
        mPropertyModel.set(TabProperties.TAB_ID, 1);
        mTargetPropertyModel.set(TabProperties.TAB_ID, 2);

        // Searching for tab ID 2 should find mTargetViewHolder
        SimpleRecyclerViewAdapter.ViewHolder detachedHolder =
                new SimpleRecyclerViewAdapter.ViewHolder(
                        new View(ApplicationProvider.getApplicationContext()), /* binder= */ null);
        PropertyModel detachedModel =
                new PropertyModel.Builder(TabProperties.ALL_KEYS_TAB_GRID)
                        .with(TabProperties.TAB_ID, 2)
                        .build();
        detachedHolder.model = detachedModel;

        RecyclerView.ViewHolder found = mCallback.findLiveViewHolder(mRecyclerView, detachedHolder);
        assertEquals(mTargetViewHolder, found);
    }

    @Test
    public void testFindLiveViewHolder_GroupHeader() {
        Token groupId = new Token(1L, 2L);
        mPropertyModel.set(TabProperties.TAB_GROUP_HEADER_ID, groupId);
        setItemViewType(mViewHolder, TabProperties.UiType.TAB_GROUP);

        mockRecyclerViewChildren(mViewHolder);

        SimpleRecyclerViewAdapter.ViewHolder detachedHeader =
                new SimpleRecyclerViewAdapter.ViewHolder(
                        new View(ApplicationProvider.getApplicationContext()), /* binder= */ null);
        PropertyModel detachedHeaderModel =
                new PropertyModel.Builder(TabProperties.ALL_KEYS_TAB_GRID)
                        .with(TabProperties.TAB_GROUP_HEADER_ID, groupId)
                        .build();
        detachedHeader.model = detachedHeaderModel;
        setItemViewType(detachedHeader, TabProperties.UiType.TAB_GROUP);

        RecyclerView.ViewHolder found = mCallback.findLiveViewHolder(mRecyclerView, detachedHeader);
        assertEquals(mViewHolder, found);
    }

    @Test
    public void testCollapseAndRestoreDraggedItem() {
        View realView = new View(ApplicationProvider.getApplicationContext());
        RecyclerView.LayoutParams params = new RecyclerView.LayoutParams(100, 200);
        params.topMargin = 10;
        params.bottomMargin = 20;
        params.setMarginStart(5);
        params.setMarginEnd(8);
        realView.setLayoutParams(params);
        realView.setAlpha(1.0f);

        SimpleRecyclerViewAdapter.ViewHolder realHolder =
                new SimpleRecyclerViewAdapter.ViewHolder(realView, null);
        realHolder.model = mPropertyModel;

        assertFalse(mCallback.isDraggedItemCollapsed());

        // Collapse dragged item
        mCallback.collapseDraggedItem(realHolder);
        assertTrue(mCallback.isDraggedItemCollapsed());
        assertEquals(View.GONE, realView.getVisibility());
        assertEquals(0f, realView.getAlpha(), 0.0f);
        RecyclerView.LayoutParams collapsedParams =
                (RecyclerView.LayoutParams) realView.getLayoutParams();
        assertEquals(0, collapsedParams.width);
        assertEquals(0, collapsedParams.height);
        assertEquals(0, collapsedParams.topMargin);
        assertEquals(0, collapsedParams.bottomMargin);
        assertEquals(0, collapsedParams.getMarginStart());
        assertEquals(0, collapsedParams.getMarginEnd());

        // Restore dragged item immediately
        mCallback.restoreDraggedItem(/* isOSNewWindowDrop= */ false);
        assertFalse(mCallback.isDraggedItemCollapsed());
        assertEquals(View.VISIBLE, realView.getVisibility());
        assertEquals(1.0f, realView.getAlpha(), 0.0f);
        RecyclerView.LayoutParams restoredParams =
                (RecyclerView.LayoutParams) realView.getLayoutParams();
        assertEquals(100, restoredParams.width);
        assertEquals(200, restoredParams.height);
        assertEquals(10, restoredParams.topMargin);
        assertEquals(20, restoredParams.bottomMargin);
        assertEquals(5, restoredParams.getMarginStart());
        assertEquals(8, restoredParams.getMarginEnd());
    }

    @Test
    public void testRestoreDraggedItem_OSNewWindowDrop() {
        View realView = new View(ApplicationProvider.getApplicationContext());
        RecyclerView.LayoutParams params = new RecyclerView.LayoutParams(100, 200);
        realView.setLayoutParams(params);
        SimpleRecyclerViewAdapter.ViewHolder realHolder =
                new SimpleRecyclerViewAdapter.ViewHolder(realView, null);
        realHolder.model = mPropertyModel;

        mCallback.collapseDraggedItem(realHolder);
        assertTrue(mCallback.isDraggedItemCollapsed());

        // Restore with OS new window drop (delayed)
        mCallback.restoreDraggedItem(/* isOSNewWindowDrop= */ true);
        assertFalse(mCallback.isDraggedItemCollapsed());
        assertEquals(View.GONE, realView.getVisibility());

        // Run delayed runnable
        assertNotNull(mCallback.mDelayedExternalItemRestorationRunnable);
        mCallback.mDelayedExternalItemRestorationRunnable.run();

        assertEquals(View.VISIBLE, realView.getVisibility());
        RecyclerView.LayoutParams restoredParams =
                (RecyclerView.LayoutParams) realView.getLayoutParams();
        assertEquals(100, restoredParams.width);
        assertEquals(200, restoredParams.height);
    }

    @Test
    public void testRestoreDraggedItem_OSNewWindowDrop_DetachedBeforeDelay_CancelsRestoration() {
        android.widget.FrameLayout parent =
                new android.widget.FrameLayout(ApplicationProvider.getApplicationContext());
        View realView = new View(ApplicationProvider.getApplicationContext());
        RecyclerView.LayoutParams params = new RecyclerView.LayoutParams(100, 200);
        realView.setLayoutParams(params);
        parent.addView(realView);

        SimpleRecyclerViewAdapter.ViewHolder realHolder =
                new SimpleRecyclerViewAdapter.ViewHolder(realView, null);
        realHolder.model = mPropertyModel;

        mCallback.collapseDraggedItem(realHolder);
        assertTrue(mCallback.isDraggedItemCollapsed());

        // Restore with OS new window drop (delayed)
        mCallback.restoreDraggedItem(/* isOSNewWindowDrop= */ true);
        assertFalse(mCallback.isDraggedItemCollapsed());
        assertEquals(View.GONE, realView.getVisibility());
        assertNotNull(mCallback.mDelayedExternalItemRestorationRunnable);

        // When tab is removed upon reparenting, RecyclerView detaches the view.
        parent.removeView(realView);
        mCallback
                .getDelayedExternalItemRestorationDetachListenerForTesting()
                .onViewDetachedFromWindow(realView);

        // Delayed runnable should be cancelled and null.
        assertNull(mCallback.mDelayedExternalItemRestorationRunnable);
        // The view must be restored to VISIBLE and original dimensions before recycling.
        assertEquals(View.VISIBLE, realView.getVisibility());
        assertEquals(100, realView.getLayoutParams().width);
        assertEquals(200, realView.getLayoutParams().height);
    }

    @Test
    public void testCancelDelayedExternalItemRestoration() {
        View realView = new View(ApplicationProvider.getApplicationContext());
        RecyclerView.LayoutParams params = new RecyclerView.LayoutParams(100, 200);
        realView.setLayoutParams(params);
        SimpleRecyclerViewAdapter.ViewHolder realHolder =
                new SimpleRecyclerViewAdapter.ViewHolder(realView, null);
        realHolder.model = mPropertyModel;

        mCallback.collapseDraggedItem(realHolder);
        mCallback.restoreDraggedItem(/* isOSNewWindowDrop= */ true);
        assertNotNull(mCallback.mDelayedExternalItemRestorationRunnable);

        mCallback.cancelDelayedExternalItemRestoration();

        assertNull(mCallback.mDelayedExternalItemRestorationRunnable);
        assertEquals(View.VISIBLE, realView.getVisibility());
        assertEquals(100, realView.getLayoutParams().width);
        assertEquals(200, realView.getLayoutParams().height);
    }

    @Test
    public void testOnExternalDragItemRebound_WhenCollapsed() {
        View realView = new View(ApplicationProvider.getApplicationContext());
        RecyclerView.LayoutParams params = new RecyclerView.LayoutParams(100, 200);
        realView.setLayoutParams(params);
        SimpleRecyclerViewAdapter.ViewHolder realHolder =
                new SimpleRecyclerViewAdapter.ViewHolder(realView, null);
        realHolder.model = mPropertyModel;

        mCallback.collapseDraggedItem(realHolder);
        assertTrue(mCallback.isDraggedItemCollapsed());

        View newItemView = new View(ApplicationProvider.getApplicationContext());
        RecyclerView.LayoutParams newParams = new RecyclerView.LayoutParams(100, 200);
        newItemView.setLayoutParams(newParams);
        SimpleRecyclerViewAdapter.ViewHolder newHolder =
                new SimpleRecyclerViewAdapter.ViewHolder(newItemView, null);
        newHolder.model = mPropertyModel;

        mCallback.onExternalDragItemRebound(realHolder, newHolder);

        assertEquals(View.GONE, newItemView.getVisibility());
        assertEquals(0f, newItemView.getAlpha(), 0.0f);
        RecyclerView.LayoutParams reboundParams =
                (RecyclerView.LayoutParams) newItemView.getLayoutParams();
        assertEquals(0, reboundParams.width);
        assertEquals(0, reboundParams.height);

        // Verify that upon re-entering the tabstrip, the rebound ViewHolder is properly restored
        mCallback.restoreDraggedItem(/* isOSNewWindowDrop= */ false);
        assertFalse(mCallback.isDraggedItemCollapsed());
        assertEquals(View.VISIBLE, newItemView.getVisibility());
        assertEquals(1.0f, newItemView.getAlpha(), 0.0f);
        assertEquals(100, newItemView.getLayoutParams().width);
        assertEquals(200, newItemView.getLayoutParams().height);
    }

    @Test
    public void testCollapseAndRestore_MultipleCycles() {
        View realView = new View(ApplicationProvider.getApplicationContext());
        RecyclerView.LayoutParams params = new RecyclerView.LayoutParams(100, 200);
        realView.setLayoutParams(params);
        realView.setAlpha(1.0f);
        SimpleRecyclerViewAdapter.ViewHolder realHolder =
                new SimpleRecyclerViewAdapter.ViewHolder(realView, null);
        realHolder.model = mPropertyModel;

        mockRecyclerViewChildren(realHolder);

        // Cycle 1: Collapse -> Restore
        mCallback.collapseDraggedItem(realHolder);
        assertEquals(View.GONE, realView.getVisibility());
        mCallback.restoreDraggedItem(/* isOSNewWindowDrop= */ false);
        assertEquals(View.VISIBLE, realView.getVisibility());
        assertEquals(100, realView.getLayoutParams().width);
        assertEquals(200, realView.getLayoutParams().height);

        // Cycle 2: Secondary Exit (pass null to resolve live holder) -> Restore
        mCallback.collapseDraggedItem(null);
        assertEquals(View.GONE, realView.getVisibility());
        mCallback.restoreDraggedItem(/* isOSNewWindowDrop= */ false);
        assertEquals(View.VISIBLE, realView.getVisibility());
        assertEquals(100, realView.getLayoutParams().width);
        assertEquals(200, realView.getLayoutParams().height);

        // Cycle 3: Tertiary Exit -> Restore
        mCallback.collapseDraggedItem(null);
        assertEquals(View.GONE, realView.getVisibility());
        mCallback.restoreDraggedItem(/* isOSNewWindowDrop= */ false);
        assertEquals(View.VISIBLE, realView.getVisibility());
        assertEquals(100, realView.getLayoutParams().width);
        assertEquals(200, realView.getLayoutParams().height);
    }

    @Test
    public void testRestoreDraggedItem_OSNewWindowDrop_Detached_RestoresViewProperties() {
        View realView = new View(ApplicationProvider.getApplicationContext());
        RecyclerView.LayoutParams params = new RecyclerView.LayoutParams(100, 200);
        realView.setLayoutParams(params);
        realView.setAlpha(1.0f);
        SimpleRecyclerViewAdapter.ViewHolder realHolder =
                new SimpleRecyclerViewAdapter.ViewHolder(realView, null);
        realHolder.model = mPropertyModel;

        mockRecyclerViewChildren(realHolder);

        // 1. Collapse the item
        mCallback.collapseDraggedItem(realHolder);
        assertEquals(View.GONE, realView.getVisibility());
        assertEquals(0f, realView.getAlpha(), 0.0f);
        assertEquals(0, realView.getLayoutParams().width);
        assertEquals(0, realView.getLayoutParams().height);

        // 2. Schedule delayed restoration for OS new window drop
        mCallback.restoreDraggedItem(/* isOSNewWindowDrop= */ true);

        // 3. Tab is removed from TabModel -> view is detached from window before delay completes
        View.OnAttachStateChangeListener detachListener =
                mCallback.getDelayedExternalItemRestorationDetachListenerForTesting();
        detachListener.onViewDetachedFromWindow(realView);

        // 4. Verify the detached view is immediately restored so it enters RecycledViewPool cleanly
        assertEquals(View.VISIBLE, realView.getVisibility());
        assertEquals(1.0f, realView.getAlpha(), 0.0f);
        assertEquals(100, realView.getLayoutParams().width);
        assertEquals(200, realView.getLayoutParams().height);
    }

    private SimpleRecyclerViewAdapter.ViewHolder createGroupHeaderViewHolder(
            Token groupId, int width, int height) {
        View view = new View(ApplicationProvider.getApplicationContext());
        view.setLayoutParams(new RecyclerView.LayoutParams(width, height));
        view.setAlpha(1.0f);
        PropertyModel model =
                new PropertyModel.Builder(TabProperties.ALL_KEYS_TAB_GRID)
                        .with(
                                TabListModel.CardProperties.CARD_TYPE,
                                TabListModel.CardProperties.ModelType.TAB)
                        .with(TabProperties.TAB_GROUP_HEADER_ID, groupId)
                        .build();
        SimpleRecyclerViewAdapter.ViewHolder holder =
                new SimpleRecyclerViewAdapter.ViewHolder(view, null);
        setItemViewType(holder, TabProperties.UiType.TAB_GROUP);
        holder.model = model;
        return holder;
    }

    private SimpleRecyclerViewAdapter.ViewHolder createGroupChildViewHolder(
            int tabId, Token groupId, int width, int height) {
        View view = new View(ApplicationProvider.getApplicationContext());
        view.setLayoutParams(new RecyclerView.LayoutParams(width, height));
        view.setAlpha(1.0f);
        PropertyModel model =
                new PropertyModel.Builder(TabProperties.ALL_KEYS_TAB_GRID)
                        .with(
                                TabListModel.CardProperties.CARD_TYPE,
                                TabListModel.CardProperties.ModelType.TAB)
                        .with(TabProperties.TAB_ID, tabId)
                        .with(TabProperties.TAB_GROUP_ID, groupId)
                        .build();
        SimpleRecyclerViewAdapter.ViewHolder holder =
                new SimpleRecyclerViewAdapter.ViewHolder(view, null);
        setItemViewType(holder, TabProperties.UiType.TAB);
        holder.model = model;
        return holder;
    }

    private void mockRecyclerViewChildren(RecyclerView.ViewHolder... holders) {
        mAdapter.setHolders(mRecyclerView, holders);
    }

    @Test
    public void testCollapseAndRestoreDraggedItem_TabGroup_CollapsesAndRestoresAllGroupViews() {
        Token groupId = new Token(10L, 20L);
        SimpleRecyclerViewAdapter.ViewHolder headerHolder =
                createGroupHeaderViewHolder(groupId, 100, 50);
        SimpleRecyclerViewAdapter.ViewHolder childHolder1 =
                createGroupChildViewHolder(2, groupId, 100, 60);
        SimpleRecyclerViewAdapter.ViewHolder childHolder2 =
                createGroupChildViewHolder(3, groupId, 100, 60);
        mockRecyclerViewChildren(headerHolder, childHolder1, childHolder2);

        // 1. Collapse the dragged tab group
        mCallback.collapseDraggedItem(headerHolder);
        assertTrue(mCallback.isDraggedItemCollapsed());

        // Header and all children must be collapsed to 0px and GONE
        assertEquals(View.GONE, headerHolder.itemView.getVisibility());
        assertEquals(0f, headerHolder.itemView.getAlpha(), 0.0f);
        assertEquals(0, headerHolder.itemView.getLayoutParams().width);
        assertEquals(0, headerHolder.itemView.getLayoutParams().height);

        assertEquals(View.GONE, childHolder1.itemView.getVisibility());
        assertEquals(0f, childHolder1.itemView.getAlpha(), 0.0f);
        assertEquals(0, childHolder1.itemView.getLayoutParams().width);
        assertEquals(0, childHolder1.itemView.getLayoutParams().height);

        assertEquals(View.GONE, childHolder2.itemView.getVisibility());
        assertEquals(0f, childHolder2.itemView.getAlpha(), 0.0f);
        assertEquals(0, childHolder2.itemView.getLayoutParams().width);
        assertEquals(0, childHolder2.itemView.getLayoutParams().height);

        // 2. Restore dragged tab group (e.g. re-entering originating window)
        mCallback.restoreDraggedItem(/* isOSNewWindowDrop= */ false);
        assertFalse(mCallback.isDraggedItemCollapsed());

        // Header and all children must be restored to VISIBLE and original dimensions
        assertEquals(View.VISIBLE, headerHolder.itemView.getVisibility());
        assertEquals(1.0f, headerHolder.itemView.getAlpha(), 0.0f);
        assertEquals(100, headerHolder.itemView.getLayoutParams().width);
        assertEquals(50, headerHolder.itemView.getLayoutParams().height);

        assertEquals(View.VISIBLE, childHolder1.itemView.getVisibility());
        assertEquals(1.0f, childHolder1.itemView.getAlpha(), 0.0f);
        assertEquals(100, childHolder1.itemView.getLayoutParams().width);
        assertEquals(60, childHolder1.itemView.getLayoutParams().height);

        assertEquals(View.VISIBLE, childHolder2.itemView.getVisibility());
        assertEquals(1.0f, childHolder2.itemView.getAlpha(), 0.0f);
        assertEquals(100, childHolder2.itemView.getLayoutParams().width);
        assertEquals(60, childHolder2.itemView.getLayoutParams().height);
    }

    @Test
    public void testCollapseDraggedItem_TabGroup_ClearsOverlayAndResetsTranslations() {
        Token groupId = new Token(10L, 20L);

        SimpleRecyclerViewAdapter.ViewHolder headerHolder =
                createGroupHeaderViewHolder(groupId, 100, 50);
        SimpleRecyclerViewAdapter.ViewHolder childHolder =
                createGroupChildViewHolder(2, groupId, 100, 60);
        View childView = childHolder.itemView;
        childView.setTranslationY(75f);
        childView.setTranslationZ(10f);
        mockRecyclerViewChildren(headerHolder, childHolder);

        // Collapse dragged tab group
        mCallback.collapseDraggedItem(headerHolder);

        // Child translation must be reset to 0f and overlay cleared
        assertEquals(0f, childView.getTranslationY(), 0.0f);
        assertEquals(0f, childView.getTranslationZ(), 0.0f);
        assertEquals(mRecyclerView, childView.getParent());
    }

    @Test
    public void testOnChildDraw_WhenCollapsed_DoesNotTranslateOrAddChildrenToOverlay() {
        Token groupId = new Token(10L, 20L);

        SimpleRecyclerViewAdapter.ViewHolder headerHolder =
                createGroupHeaderViewHolder(groupId, 100, 50);
        SimpleRecyclerViewAdapter.ViewHolder childHolder =
                createGroupChildViewHolder(2, groupId, 100, 60);
        View childView = childHolder.itemView;
        mockRecyclerViewChildren(headerHolder, childHolder);

        // Collapse dragged tab group
        mCallback.collapseDraggedItem(headerHolder);
        assertTrue(mCallback.isDraggedItemCollapsed());

        // Subsequent onChildDraw while collapsed must not alter child translations or add to
        // overlay
        mCallback.onChildDraw(
                mCanvas,
                mRecyclerView,
                headerHolder,
                /* dX= */ 0f,
                /* dY= */ 200f,
                ItemTouchHelper.ACTION_STATE_DRAG,
                /* isCurrentlyActive= */ true);

        assertEquals(0f, childView.getTranslationY(), 0.0f);
        assertEquals(mRecyclerView, childView.getParent());
        assertEquals(View.GONE, childView.getVisibility());
        assertEquals(0f, childView.getAlpha(), 0.0f);
    }

    @Test
    public void
            testOnExternalDragItemRebound_CollapsedGroupChild_RestoresOldHolderAndCollapsesNewHolder() {
        Token groupId = new Token(10L, 20L);

        SimpleRecyclerViewAdapter.ViewHolder headerHolder =
                createGroupHeaderViewHolder(groupId, 100, 50);
        SimpleRecyclerViewAdapter.ViewHolder childHolder =
                createGroupChildViewHolder(2, groupId, 100, 60);
        View childView = childHolder.itemView;
        mockRecyclerViewChildren(headerHolder, childHolder);

        // Collapse the dragged tab group
        mCallback.collapseDraggedItem(headerHolder);
        assertTrue(mCallback.isDraggedItemCollapsed());

        // Rebound childHolder to a new ViewHolder representing the same group child tab
        SimpleRecyclerViewAdapter.ViewHolder newChildHolder =
                createGroupChildViewHolder(2, groupId, 100, 60);
        View newChildView = newChildHolder.itemView;

        mCallback.onExternalDragItemRebound(childHolder, newChildHolder);

        // old childHolder must be restored to VISIBLE and original dimensions
        assertEquals(View.VISIBLE, childView.getVisibility());
        assertEquals(1.0f, childView.getAlpha(), 0.0f);
        assertEquals(100, childView.getLayoutParams().width);
        assertEquals(60, childView.getLayoutParams().height);

        // newChildHolder must be collapsed to GONE and 0px
        assertEquals(View.GONE, newChildView.getVisibility());
        assertEquals(0f, newChildView.getAlpha(), 0.0f);
        assertEquals(0, newChildView.getLayoutParams().width);
        assertEquals(0, newChildView.getLayoutParams().height);
    }

    @Test
    public void
            testOnExternalDragItemRebound_CollapsedGroupChild_ReboundToUnrelatedTab_RestoresOldHolder() {
        Token groupId = new Token(10L, 20L);

        SimpleRecyclerViewAdapter.ViewHolder headerHolder =
                createGroupHeaderViewHolder(groupId, 100, 50);
        SimpleRecyclerViewAdapter.ViewHolder childHolder =
                createGroupChildViewHolder(2, groupId, 100, 60);
        View childView = childHolder.itemView;
        mockRecyclerViewChildren(headerHolder, childHolder);

        // Collapse the dragged tab group
        mCallback.collapseDraggedItem(headerHolder);
        assertTrue(mCallback.isDraggedItemCollapsed());

        // Rebound childHolder to an unrelated tab (different tab ID, no group)
        SimpleRecyclerViewAdapter.ViewHolder unrelatedHolder =
                createGroupChildViewHolder(99, null, 100, 70);
        View unrelatedView = unrelatedHolder.itemView;

        mCallback.onExternalDragItemRebound(childHolder, unrelatedHolder);

        // Old childHolder must be restored because it's no longer the collapsed drag item
        assertEquals(View.VISIBLE, childView.getVisibility());
        assertEquals(1.0f, childView.getAlpha(), 0.0f);
        assertEquals(100, childView.getLayoutParams().width);
        assertEquals(60, childView.getLayoutParams().height);

        // Unrelated holder should not be collapsed
        assertEquals(View.VISIBLE, unrelatedView.getVisibility());
        assertEquals(100, unrelatedView.getLayoutParams().width);
        assertEquals(70, unrelatedView.getLayoutParams().height);
    }

    @Test
    public void testCollapseAndRestore_TabGroup_MultipleCycles() {
        Token groupId = new Token(10L, 20L);

        SimpleRecyclerViewAdapter.ViewHolder headerHolder =
                createGroupHeaderViewHolder(groupId, 100, 50);
        SimpleRecyclerViewAdapter.ViewHolder childHolder =
                createGroupChildViewHolder(2, groupId, 100, 60);
        View headerView = headerHolder.itemView;
        View childView = childHolder.itemView;
        mockRecyclerViewChildren(headerHolder, childHolder);

        // Cycle 1: Drag Exit (Collapse) -> Drag Enter (Restore)
        mCallback.collapseDraggedItem(headerHolder);
        assertTrue(mCallback.isDraggedItemCollapsed());
        assertEquals(View.GONE, headerView.getVisibility());
        assertEquals(View.GONE, childView.getVisibility());

        mCallback.restoreDraggedItem(/* isOSNewWindowDrop= */ false);
        assertFalse(mCallback.isDraggedItemCollapsed());
        assertEquals(View.VISIBLE, headerView.getVisibility());
        assertEquals(View.VISIBLE, childView.getVisibility());
        assertEquals(50, headerView.getLayoutParams().height);
        assertEquals(60, childView.getLayoutParams().height);

        // Cycle 2: Secondary Drag Exit (null holder lookup) -> Drag Enter (Restore)
        mCallback.collapseDraggedItem(null);
        assertTrue(mCallback.isDraggedItemCollapsed());
        assertEquals(View.GONE, headerView.getVisibility());
        assertEquals(View.GONE, childView.getVisibility());

        mCallback.restoreDraggedItem(/* isOSNewWindowDrop= */ false);
        assertFalse(mCallback.isDraggedItemCollapsed());
        assertEquals(View.VISIBLE, headerView.getVisibility());
        assertEquals(View.VISIBLE, childView.getVisibility());
        assertEquals(50, headerView.getLayoutParams().height);
        assertEquals(60, childView.getLayoutParams().height);
    }

    @Test
    public void testRestoreDraggedItem_OSNewWindowDrop_ChildDetached_RestoresAllGroupViews() {
        Token groupId = new Token(10L, 20L);

        SimpleRecyclerViewAdapter.ViewHolder headerHolder =
                createGroupHeaderViewHolder(groupId, 100, 50);
        SimpleRecyclerViewAdapter.ViewHolder childHolder =
                createGroupChildViewHolder(2, groupId, 100, 60);
        View headerView = headerHolder.itemView;
        View childView = childHolder.itemView;
        mockRecyclerViewChildren(headerHolder, childHolder);

        // 1. Collapse the dragged tab group
        mCallback.collapseDraggedItem(headerHolder);
        assertTrue(mCallback.isDraggedItemCollapsed());

        // 2. Schedule delayed restoration for OS new window drop
        mCallback.restoreDraggedItem(/* isOSNewWindowDrop= */ true);
        assertFalse(mCallback.isDraggedItemCollapsed());
        assertEquals(View.GONE, headerView.getVisibility());
        assertEquals(View.GONE, childView.getVisibility());

        // 3. Child view is detached upon tab reparenting before delay completes
        View.OnAttachStateChangeListener detachListener =
                mCallback.getDelayedExternalItemRestorationDetachListenerForTesting();
        detachListener.onViewDetachedFromWindow(childView);

        // 4. Verify all group views are immediately restored to clean state for RecycledViewPool
        assertEquals(View.VISIBLE, headerView.getVisibility());
        assertEquals(1.0f, headerView.getAlpha(), 0.0f);
        assertEquals(100, headerView.getLayoutParams().width);
        assertEquals(50, headerView.getLayoutParams().height);

        assertEquals(View.VISIBLE, childView.getVisibility());
        assertEquals(1.0f, childView.getAlpha(), 0.0f);
        assertEquals(100, childView.getLayoutParams().width);
        assertEquals(60, childView.getLayoutParams().height);
    }

    @Test
    public void testCollapseAndRestoreDraggedItem_PinnedTab_RestoresVisibilityAndDimensions() {
        View pinnedView = new View(ApplicationProvider.getApplicationContext());
        pinnedView.setLayoutParams(new RecyclerView.LayoutParams(42, 32));
        pinnedView.setAlpha(1.0f);

        PropertyModel pinnedModel =
                new PropertyModel.Builder(TabProperties.ALL_KEYS_TAB_GRID)
                        .with(
                                TabListModel.CardProperties.CARD_TYPE,
                                TabListModel.CardProperties.ModelType.TAB)
                        .with(TabProperties.TAB_ID, 1)
                        .with(TabProperties.IS_PINNED, true)
                        .build();
        SimpleRecyclerViewAdapter.ViewHolder pinnedHolder =
                new SimpleRecyclerViewAdapter.ViewHolder(pinnedView, null);
        pinnedHolder.model = pinnedModel;

        mockRecyclerViewChildren(pinnedHolder);

        // 1. Collapse pinned tab
        mCallback.collapseDraggedItem(pinnedHolder);
        assertTrue(mCallback.isDraggedItemCollapsed());
        assertEquals(View.GONE, pinnedView.getVisibility());
        assertEquals(0f, pinnedView.getAlpha(), 0.0f);
        assertEquals(0, pinnedView.getLayoutParams().width);
        assertEquals(0, pinnedView.getLayoutParams().height);

        // 2. Restore pinned tab (e.g. re-entering originating window)
        mCallback.restoreDraggedItem(/* isOSNewWindowDrop= */ false);
        assertFalse(mCallback.isDraggedItemCollapsed());
        assertEquals(View.VISIBLE, pinnedView.getVisibility());
        assertEquals(1.0f, pinnedView.getAlpha(), 0.0f);
        assertEquals(42, pinnedView.getLayoutParams().width);
        assertEquals(32, pinnedView.getLayoutParams().height);
    }

    @Test
    public void testRestoreDraggedItem_HiddenPinnedPlaceholder_RemainsGone() {
        View placeholderView = new View(ApplicationProvider.getApplicationContext());
        placeholderView.setId(R.id.hidden_pinned_tab);
        placeholderView.setLayoutParams(new RecyclerView.LayoutParams(0, 0));
        placeholderView.setVisibility(View.GONE);

        PropertyModel placeholderModel =
                new PropertyModel.Builder(TabProperties.ALL_KEYS_TAB_GRID)
                        .with(
                                TabListModel.CardProperties.CARD_TYPE,
                                TabListModel.CardProperties.ModelType.TAB)
                        .with(TabProperties.TAB_ID, 1)
                        .with(TabProperties.IS_PINNED, true)
                        .build();
        SimpleRecyclerViewAdapter.ViewHolder placeholderHolder =
                new SimpleRecyclerViewAdapter.ViewHolder(placeholderView, null);
        placeholderHolder.model = placeholderModel;

        mockRecyclerViewChildren(placeholderHolder);

        mCallback.collapseDraggedItem(placeholderHolder);
        mCallback.restoreDraggedItem(/* isOSNewWindowDrop= */ false);

        // Placeholder in regular tab list should remain GONE
        assertEquals(View.GONE, placeholderView.getVisibility());
    }

    @Test
    public void testChooseDropTarget_WhenCollapsed_ReturnsNull() {
        RecyclerView.ViewHolder selected = createGroupHeaderViewHolder(new Token(1L, 2L), 100, 50);
        RecyclerView.ViewHolder target = createGroupChildViewHolder(2, null, 100, 50);
        List<RecyclerView.ViewHolder> targets = List.of(target);

        mCallback.collapseDraggedItem(selected);
        assertTrue(mCallback.isDraggedItemCollapsed());

        assertNull(mCallback.chooseDropTarget(selected, targets, /* curX= */ 0, /* curY= */ 100));
    }

    @Test
    public void testChooseDropTarget_WhenHeightOrWidthZero_ReturnsNull() {
        RecyclerView.ViewHolder selected = createGroupHeaderViewHolder(new Token(1L, 2L), 0, 0);
        RecyclerView.ViewHolder target = createGroupChildViewHolder(2, null, 100, 50);
        List<RecyclerView.ViewHolder> targets = List.of(target);

        assertNull(mCallback.chooseDropTarget(selected, targets, /* curX= */ 0, /* curY= */ 100));
    }

    @Test
    public void testHasDragEscapedBounds_WhenCollapsed_ReturnsFalse() {
        SimpleRecyclerViewAdapter.ViewHolder childHolder =
                createGroupChildViewHolder(2, new Token(1L, 2L), 100, 60);

        mCallback.collapseDraggedItem(childHolder);
        assertTrue(mCallback.isDraggedItemCollapsed());

        assertFalse(
                mCallback.hasDragEscapedBounds(
                        mRecyclerView,
                        childHolder,
                        /* x= */ 0,
                        /* y= */ 500,
                        /* dx= */ 0f,
                        /* dy= */ 100f));
    }

    @Test
    public void testRestoreDraggedItem_AfterRebind_RestoresLiveViewsInRecyclerView() {
        Token groupId = new Token(10L, 20L);
        SimpleRecyclerViewAdapter.ViewHolder headerHolder =
                createGroupHeaderViewHolder(groupId, 100, 50);
        SimpleRecyclerViewAdapter.ViewHolder childHolder =
                createGroupChildViewHolder(2, groupId, 100, 60);
        mockRecyclerViewChildren(headerHolder, childHolder);

        // 1. Collapse
        mCallback.collapseDraggedItem(headerHolder);
        assertTrue(mCallback.isDraggedItemCollapsed());

        // 2. Simulate RecyclerView rebind creating new ViewHolders for the same group
        SimpleRecyclerViewAdapter.ViewHolder reboundHeader =
                createGroupHeaderViewHolder(groupId, 0, 0);
        SimpleRecyclerViewAdapter.ViewHolder reboundChild =
                createGroupChildViewHolder(2, groupId, 0, 0);
        reboundHeader.itemView.setVisibility(View.GONE);
        reboundChild.itemView.setVisibility(View.GONE);
        mockRecyclerViewChildren(reboundHeader, reboundChild);

        // 3. Restore
        mCallback.restoreDraggedItem(/* isOSNewWindowDrop= */ false);
        assertFalse(mCallback.isDraggedItemCollapsed());

        // Both live rebound views must be restored to VISIBLE with non-zero dimensions
        assertEquals(View.VISIBLE, reboundHeader.itemView.getVisibility());
        assertEquals(1.0f, reboundHeader.itemView.getAlpha(), 0.0f);
        assertEquals(100, reboundHeader.itemView.getLayoutParams().width);
        assertEquals(50, reboundHeader.itemView.getLayoutParams().height);

        assertEquals(View.VISIBLE, reboundChild.itemView.getVisibility());
        assertEquals(1.0f, reboundChild.itemView.getAlpha(), 0.0f);
        assertEquals(100, reboundChild.itemView.getLayoutParams().width);
        assertEquals(60, reboundChild.itemView.getLayoutParams().height);
    }

    @Test
    public void
            testCollapseDraggedItem_TabGroup_OffscreenChildrenAttachedDuringDrag_AreCollapsed() {
        Token groupId = new Token(10L, 20L);
        SimpleRecyclerViewAdapter.ViewHolder headerHolder =
                createGroupHeaderViewHolder(groupId, 100, 50);
        mockRecyclerViewChildren(headerHolder);

        // 1. Collapse the dragged tab group
        mCallback.collapseDraggedItem(headerHolder);
        assertTrue(mCallback.isDraggedItemCollapsed());

        assertEquals(View.GONE, headerHolder.itemView.getVisibility());
        assertEquals(0, headerHolder.itemView.getLayoutParams().height);

        // 2. An off-screen child tab attaches to RecyclerView during layout/drag
        SimpleRecyclerViewAdapter.ViewHolder childHolder1 =
                createGroupChildViewHolder(2, groupId, 100, 60);
        mockRecyclerViewChildren(headerHolder, childHolder1);

        RecyclerView.OnChildAttachStateChangeListener attachListener =
                mCallback.getOnChildAttachStateChangeListenerForTesting();
        assertNotNull(attachListener);
        attachListener.onChildViewAttachedToWindow(childHolder1.itemView);

        // Child must be immediately collapsed to 0px, alpha 0, and GONE
        assertEquals(View.GONE, childHolder1.itemView.getVisibility());
        assertEquals(0f, childHolder1.itemView.getAlpha(), 0.0f);
        assertEquals(0, childHolder1.itemView.getLayoutParams().width);
        assertEquals(0, childHolder1.itemView.getLayoutParams().height);

        // 3. Restore dragged tab group on re-entry
        mockRecyclerViewChildren(headerHolder, childHolder1);
        mCallback.restoreDraggedItem(/* isOSNewWindowDrop= */ false);
        assertFalse(mCallback.isDraggedItemCollapsed());

        assertEquals(View.VISIBLE, childHolder1.itemView.getVisibility());
        assertEquals(1.0f, childHolder1.itemView.getAlpha(), 0.0f);
        assertEquals(100, childHolder1.itemView.getLayoutParams().width);
        assertEquals(60, childHolder1.itemView.getLayoutParams().height);
    }

    @Test
    public void testCollapseDraggedItem_TabGroup_UnrelatedTabAttachedDuringDrag_IsNotCollapsed() {
        Token groupId = new Token(10L, 20L);
        SimpleRecyclerViewAdapter.ViewHolder headerHolder =
                createGroupHeaderViewHolder(groupId, 100, 50);
        mockRecyclerViewChildren(headerHolder);

        mCallback.collapseDraggedItem(headerHolder);
        assertTrue(mCallback.isDraggedItemCollapsed());

        // Unrelated tab attaches
        SimpleRecyclerViewAdapter.ViewHolder unrelatedHolder =
                createGroupChildViewHolder(99, new Token(30L, 40L), 100, 60);
        mockRecyclerViewChildren(headerHolder, unrelatedHolder);

        RecyclerView.OnChildAttachStateChangeListener attachListener =
                mCallback.getOnChildAttachStateChangeListenerForTesting();
        attachListener.onChildViewAttachedToWindow(unrelatedHolder.itemView);

        // Unrelated tab must NOT be collapsed
        assertEquals(View.VISIBLE, unrelatedHolder.itemView.getVisibility());
        assertEquals(1.0f, unrelatedHolder.itemView.getAlpha(), 0.0f);
        assertEquals(100, unrelatedHolder.itemView.getLayoutParams().width);
        assertEquals(60, unrelatedHolder.itemView.getLayoutParams().height);
    }

    @Test
    public void testCollapseViewHolder_EndsRunningItemAnimations() {
        Token groupId = new Token(10L, 20L);
        SimpleRecyclerViewAdapter.ViewHolder headerHolder =
                createGroupHeaderViewHolder(groupId, 100, 50);
        mockRecyclerViewChildren(headerHolder);

        RecyclerView.ItemAnimator itemAnimator = mock(RecyclerView.ItemAnimator.class);
        mRecyclerView.setItemAnimator(itemAnimator);

        mCallback.collapseDraggedItem(headerHolder);

        verify(itemAnimator).endAnimation(headerHolder);
    }

    @Test
    public void testSplitView_BlocksDragWhileSplitViewPresent() {
        VerticalTabListItemTouchHelperCallback callback = createCallback(mDataProvider);
        when(mDataProvider.getTabModelForTabId(1)).thenReturn(mTabModel);
        when(mDataProvider.getTabById(1)).thenReturn(mTab1);
        assertSplitViewBlocksDrag(callback);
    }

    // TODO(crbug.com/562590772): Remove once all surfaces use TabListDataProvider.
    @Test
    public void testSplitView_BlocksDragWhileSplitViewPresent_WithoutDataProvider() {
        when(mTabModel.getTabById(1)).thenReturn(mTab1);
        assertSplitViewBlocksDrag(mCallback);
    }

    private void assertSplitViewBlocksDrag(VerticalTabListItemTouchHelperCallback callback) {
        when(mTabModel.getCount()).thenReturn(2);
        when(mTabModel.getTabAt(0)).thenReturn(mTab1);
        when(mTabModel.getTabAt(1)).thenReturn(mTab2);
        when(mTabModel.indexOf(mTab1)).thenReturn(0);
        when(mTabModel.index()).thenReturn(1);
        when(mTab2.getSplitTabId()).thenReturn(SplitTabId.fromRawToken(new Token(9L, 10L)));

        assertEquals(0, callback.getMovementFlags(mRecyclerView, mViewHolder));

        // Mouse click still selects the tab, but dragging does not start ItemTouchHelper drag.
        int touchSlop = ViewConfiguration.get(mContext).getScaledTouchSlop();
        RecyclerView.OnItemTouchListener mouseListener =
                callback.createMouseDragDetector(mItemTouchHelper);
        Runnable dragStartCallback = mock(Runnable.class);
        callback.setOnDragStartCallback(dragStartCallback);

        MotionEvent downEvent = createMouseEvent(MotionEvent.ACTION_DOWN, 10f, 10f);
        MotionEvent moveEvent =
                createMouseEvent(MotionEvent.ACTION_MOVE, 10f, 10f + (touchSlop / 4f) + 5f);
        mouseListener.onInterceptTouchEvent(mRecyclerView, downEvent);
        mouseListener.onInterceptTouchEvent(mRecyclerView, moveEvent);
        verify(mTabModel).setIndex(0, TabSelectionType.FROM_USER);
        verify(mItemTouchHelper, never()).startDrag(any());
        verify(dragStartCallback, never()).run();
        downEvent.recycle();
        moveEvent.recycle();

        when(mTab2.getSplitTabId()).thenReturn(null);
        assertTrue(callback.getMovementFlags(mRecyclerView, mViewHolder) != 0);
    }

    private void setBindingAdapterPosition(RecyclerView.ViewHolder holder, int position) {
        mAdapter.setPosition(mRecyclerView, holder, position);
        assertEquals(position, holder.getBindingAdapterPosition());
    }

    private void setItemViewType(RecyclerView.ViewHolder holder, @UiType int viewType) {
        mAdapter.assignViewType(mRecyclerView, holder, viewType);
        assertEquals(viewType, holder.getItemViewType());
    }
}
