// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.components.browser_ui.widget;

import android.view.View;
import android.view.ViewGroup;

import androidx.recyclerview.widget.RecyclerView;

import org.chromium.build.annotations.NullMarked;

import java.util.function.IntSupplier;

/** Lightweight {@link RecyclerView.Adapter} factories for unit tests. */
@NullMarked
public final class TestRecyclerViewAdapter {
    private TestRecyclerViewAdapter() {}

    /**
     * Returns an adapter with {@code itemCount} placeholder {@link View}s, each sized with {@code
     * new RecyclerView.LayoutParams(itemWidth, itemHeight)}.
     */
    public static RecyclerView.Adapter<RecyclerView.ViewHolder> withFixedSizeItems(
            int itemCount, int itemWidth, int itemHeight) {
        return withFixedSizeItems(() -> itemCount, itemWidth, itemHeight);
    }

    /**
     * Returns an adapter whose item count is supplied by {@code itemCountSupplier}, with each
     * placeholder {@link View} sized using {@code (itemWidth, itemHeight)}.
     */
    public static RecyclerView.Adapter<RecyclerView.ViewHolder> withFixedSizeItems(
            IntSupplier itemCountSupplier, int itemWidth, int itemHeight) {
        return new RecyclerView.Adapter<>() {
            @Override
            public RecyclerView.ViewHolder onCreateViewHolder(ViewGroup parent, int viewType) {
                View view = new View(parent.getContext());
                view.setLayoutParams(new RecyclerView.LayoutParams(itemWidth, itemHeight));
                return new RecyclerView.ViewHolder(view) {};
            }

            @Override
            public void onBindViewHolder(RecyclerView.ViewHolder holder, int position) {}

            @Override
            public int getItemCount() {
                return itemCountSupplier.getAsInt();
            }
        };
    }

    /**
     * Returns an adapter backed by pre-built {@code views}, mapping position {@code i} to {@code
     * views[i]}.
     */
    public static RecyclerView.Adapter<RecyclerView.ViewHolder> withViews(View... views) {
        return new RecyclerView.Adapter<>() {
            @Override
            public int getItemViewType(int position) {
                return position;
            }

            @Override
            public RecyclerView.ViewHolder onCreateViewHolder(ViewGroup parent, int viewType) {
                return new RecyclerView.ViewHolder(views[viewType]) {};
            }

            @Override
            public void onBindViewHolder(RecyclerView.ViewHolder holder, int position) {}

            @Override
            public int getItemCount() {
                return views.length;
            }
        };
    }
}
