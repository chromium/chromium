// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tasks.tab_management;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.notNull;
import static org.mockito.Mockito.verify;

import static org.chromium.chrome.browser.tasks.tab_management.TabGroupListProperties.ALL_KEYS;
import static org.chromium.chrome.browser.tasks.tab_management.TabGroupListProperties.EMPTY_STATE_VISIBLE;
import static org.chromium.chrome.browser.tasks.tab_management.TabGroupListProperties.ENABLE_CONTAINMENT;
import static org.chromium.chrome.browser.tasks.tab_management.TabGroupListProperties.ON_IS_SCROLLED_CHANGED;

import android.app.Activity;
import android.view.View;

import androidx.core.util.Consumer;
import androidx.recyclerview.widget.RecyclerView;
import androidx.test.ext.junit.rules.ActivityScenarioRule;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;

import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.SettableMonotonicObservableSupplier;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.chrome.browser.tasks.tab_management.TabGroupListCoordinator.RowType;
import org.chromium.chrome.browser.ui.edge_to_edge.EdgeToEdgeController;
import org.chromium.ui.base.TestActivity;
import org.chromium.ui.modelutil.MVCListAdapter.ListItem;
import org.chromium.ui.modelutil.MVCListAdapter.ModelList;
import org.chromium.ui.modelutil.PropertyModel;

/** Unit tests for {@link TabGroupListViewCoordinator}. */
@RunWith(BaseRobolectricTestRunner.class)
public class TabGroupListViewCoordinatorUnitTest {
    @Rule
    public final MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Rule
    public ActivityScenarioRule<TestActivity> mActivityScenarioRule =
            new ActivityScenarioRule<>(TestActivity.class);

    @Mock private Consumer<Boolean> mOnIsScrolledChanged;
    @Mock private EdgeToEdgeController mEdgeToEdgeController;

    private final ModelList mModelList = new ModelList();
    private final SettableMonotonicObservableSupplier<EdgeToEdgeController> mEdgeToEdgeSupplier =
            ObservableSuppliers.createMonotonic();

    private PropertyModel mPropertyModel;
    private TabGroupListViewCoordinator mViewCoordinator;
    private RecyclerView mRecyclerView;

    @Before
    public void setUp() {
        mPropertyModel =
                new PropertyModel.Builder(ALL_KEYS)
                        .with(ON_IS_SCROLLED_CHANGED, mOnIsScrolledChanged)
                        .with(ENABLE_CONTAINMENT, true)
                        .build();
        mActivityScenarioRule.getScenario().onActivity(this::onActivity);
    }

    private void onActivity(Activity activity) {
        mViewCoordinator =
                new TabGroupListViewCoordinator(
                        activity, mModelList, mPropertyModel, mEdgeToEdgeSupplier);
        mRecyclerView = mViewCoordinator.getView().findViewById(R.id.tab_group_list_recycler_view);
    }

    @Test
    public void testPropertyModel_bindsToListView() {
        View emptyStateContainer =
                mViewCoordinator.getView().findViewById(R.id.empty_state_container);

        mPropertyModel.set(EMPTY_STATE_VISIBLE, true);

        assertEquals(View.VISIBLE, emptyStateContainer.getVisibility());
        assertEquals(View.INVISIBLE, mRecyclerView.getVisibility());
    }

    @Test
    public void testModelList_backsRecyclerViewAdapter() {
        mModelList.add(new ListItem(RowType.TAB_GROUP, new PropertyModel()));

        assertEquals(1, mRecyclerView.getAdapter().getItemCount());
    }

    @Test
    public void testCreateViewHolder_tabGroupRow() {
        View itemView = createItemView(RowType.TAB_GROUP);

        assertTrue(itemView instanceof TabGroupRowView);
    }

    @Test
    public void testCreateViewHolder_messageCards() {
        assertTrue(createItemView(RowType.TAB_GROUP_REMOVED) instanceof MessageCardView);
        assertTrue(createItemView(RowType.VERSION_OUT_OF_DATE) instanceof MessageCardView);
    }

    @Test
    public void testDestroy_unregistersEdgeToEdgeAdjuster() {
        mEdgeToEdgeSupplier.set(mEdgeToEdgeController);

        mViewCoordinator.destroy();

        verify(mEdgeToEdgeController).unregisterAdjuster(notNull());
    }

    @Test
    public void testDestroy_stopsBindingPropertyModel() {
        mViewCoordinator.destroy();

        mPropertyModel.set(EMPTY_STATE_VISIBLE, true);

        assertEquals(View.VISIBLE, mRecyclerView.getVisibility());
    }

    private View createItemView(@RowType int rowType) {
        return mRecyclerView.getAdapter().createViewHolder(mRecyclerView, rowType).itemView;
    }
}
