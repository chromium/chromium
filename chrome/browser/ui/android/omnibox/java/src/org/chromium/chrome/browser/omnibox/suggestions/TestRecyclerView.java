// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.omnibox.suggestions;

import android.content.Context;
import android.view.View;

import androidx.recyclerview.widget.RecyclerView;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;

import java.util.ArrayList;
import java.util.HashMap;
import java.util.List;
import java.util.Map;

/** Minimal {@link RecyclerView} fake storing children and registered {@link ViewHolder}s. */
@NullMarked
class TestRecyclerView extends RecyclerView {
    private final List<View> mChildren = new ArrayList<>();
    private final Map<View, ViewHolder> mViewHolders = new HashMap<>();

    TestRecyclerView(Context context) {
        super(context);
    }

    void registerViewHolder(View view, ViewHolder holder) {
        mViewHolders.put(view, holder);
    }

    @Override
    public void addView(View child) {
        mChildren.add(child);
    }

    @Override
    public int getChildCount() {
        return mChildren.size();
    }

    @Override
    public View getChildAt(int index) {
        return mChildren.get(index);
    }

    @Override
    public @Nullable ViewHolder getChildViewHolder(View child) {
        return mViewHolders.get(child);
    }
}
