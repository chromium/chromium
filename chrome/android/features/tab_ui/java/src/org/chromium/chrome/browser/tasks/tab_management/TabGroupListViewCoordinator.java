// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tasks.tab_management;

import android.content.Context;
import android.view.LayoutInflater;
import android.view.View;
import android.view.ViewGroup;

import org.chromium.base.supplier.MonotonicObservableSupplier;
import org.chromium.build.annotations.NullMarked;
import org.chromium.chrome.browser.tasks.tab_management.TabGroupListCoordinator.RowType;
import org.chromium.chrome.browser.ui.edge_to_edge.EdgeToEdgeController;
import org.chromium.chrome.browser.ui.edge_to_edge.EdgeToEdgeControllerFactory;
import org.chromium.chrome.tab_ui.R;
import org.chromium.ui.edge_to_edge.EdgeToEdgePadAdjuster;
import org.chromium.ui.modelutil.LayoutViewBuilder;
import org.chromium.ui.modelutil.MVCListAdapter.ModelList;
import org.chromium.ui.modelutil.MVCListAdapter.ViewBuilder;
import org.chromium.ui.modelutil.PropertyModel;
import org.chromium.ui.modelutil.PropertyModelChangeProcessor;
import org.chromium.ui.modelutil.SimpleRecyclerViewAdapter;

/**
 * Creates the {@link TabGroupListView} and binds the models of the tab group list to it. {@link
 * TabGroupListCoordinator} owns those models and the mediators that fill them.
 */
@NullMarked
class TabGroupListViewCoordinator {
    private final TabGroupListView mView;
    private final SimpleRecyclerViewAdapter mSimpleRecyclerViewAdapter;
    private final PropertyModelChangeProcessor mPropertyModelChangeProcessor;
    private EdgeToEdgePadAdjuster mEdgeToEdgePadAdjuster;

    /**
     * Inflates the list view and binds {@code modelList} and {@code propertyModel} to it.
     *
     * @param context Used to load resources and views.
     * @param modelList The rows of the list.
     * @param propertyModel The {@link TabGroupListProperties} of the list.
     * @param edgeToEdgeSupplier Supplier to the {@link EdgeToEdgeController} instance.
     */
    TabGroupListViewCoordinator(
            Context context,
            ModelList modelList,
            PropertyModel propertyModel,
            MonotonicObservableSupplier<EdgeToEdgeController> edgeToEdgeSupplier) {
        mSimpleRecyclerViewAdapter =
                new SimpleRecyclerViewAdapter(modelList) {
                    @Override
                    public void onViewRecycled(SimpleRecyclerViewAdapter.ViewHolder holder) {
                        if (holder.getItemViewType() == RowType.TAB_GROUP) {
                            TabGroupRowViewBinder.onViewRecycled((TabGroupRowView) holder.itemView);
                        }
                        super.onViewRecycled(holder);
                    }
                };

        ViewBuilder<TabGroupRowView> innerBuilder = new LayoutViewBuilder<>(R.layout.tab_group_row);
        ViewBuilder<TabGroupRowView> tabGroupRowLayoutBuilder =
                (ViewGroup parent) -> {
                    TabGroupRowView view = innerBuilder.buildView(parent);
                    view.setupForContainment();
                    return view;
                };

        mSimpleRecyclerViewAdapter.registerType(
                RowType.TAB_GROUP, tabGroupRowLayoutBuilder, TabGroupRowViewBinder::bind);

        mSimpleRecyclerViewAdapter.registerType(
                RowType.TAB_GROUP_REMOVED,
                new LayoutViewBuilder<MessageCardView>(R.layout.tab_grid_message_card_item),
                MessageCardViewBinder::bind);
        mSimpleRecyclerViewAdapter.registerType(
                RowType.VERSION_OUT_OF_DATE,
                new LayoutViewBuilder<MessageCardView>(R.layout.tab_grid_message_card_item),
                MessageCardViewBinder::bind);

        mView =
                (TabGroupListView)
                        LayoutInflater.from(context)
                                .inflate(R.layout.tab_group_list, /* root= */ null);
        mPropertyModelChangeProcessor =
                PropertyModelChangeProcessor.create(
                        propertyModel, mView, TabGroupListViewBinder::bind);
        mView.setRecyclerViewAdapter(mSimpleRecyclerViewAdapter);

        mEdgeToEdgePadAdjuster =
                EdgeToEdgeControllerFactory.createForViewAndObserveSupplier(
                        mView.getRecyclerView(), edgeToEdgeSupplier);
    }

    /** Returns the root view of the list. */
    View getView() {
        return mView;
    }

    /** Permanently cleans up the list view. */
    @SuppressWarnings("NullAway")
    void destroy() {
        mSimpleRecyclerViewAdapter.destroy();
        mPropertyModelChangeProcessor.destroy();
        if (mEdgeToEdgePadAdjuster != null) {
            mEdgeToEdgePadAdjuster.destroy();
            mEdgeToEdgePadAdjuster = null;
        }
    }
}
