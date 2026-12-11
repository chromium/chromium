// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.omnibox;

import static org.chromium.build.NullUtil.assertNonNull;

import android.view.KeyEvent;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.omnibox.suggestions.SelectionController;

import java.util.List;

/**
 * SelectionController that handles selection of the views in the LocationBar. Indices remain fixed
 * to the supplied {@code selectableViews} list while invisible views are skipped during traversal,
 * ensuring visibility changes do not shift selection onto another view. At least one view (the URL
 * bar at index 0) is expected to remain visible.
 */
@NullMarked
public class LocationBarSelectionController extends SelectionController {

    private final List<SelectableView> mSelectableViews;
    private @Nullable Runnable mOnSelectionChanged;

    public interface SelectableView {
        default boolean isAutocompleteList() {
            return false;
        }

        boolean isVisible();

        void setSelected(boolean isSelected);

        void handleActivationEvent(KeyEvent event);
    }

    /**
     * @param selectableViews The list of views that this controller addresses.
     */
    public LocationBarSelectionController(List<SelectableView> selectableViews) {
        super(TraversalMode.SATURATING);
        mSelectableViews = selectableViews;
        reset();
    }

    /**
     * Sets the callback invoked whenever selection changes, and invokes it immediately to sync
     * initial state.
     *
     * <p>Not passed in the constructor to avoid invoking callbacks before callers finish assigning
     * this instance to their member fields.
     *
     * @param onSelectionChanged The callback to invoke when selection changes.
     */
    public void setSelectionChangedCallback(Runnable onSelectionChanged) {
        mOnSelectionChanged = onSelectionChanged;
        mOnSelectionChanged.run();
    }

    public SelectableView getSelectedView() {
        Integer position = getPosition();
        assertNonNull(position);
        return mSelectableViews.get(position);
    }

    public boolean selectAutocompleteList() {
        for (int i = 0; i < mSelectableViews.size(); i++) {
            SelectableView view = mSelectableViews.get(i);
            if (view.isAutocompleteList() && view.isVisible()) {
                return setPosition(i);
            }
        }
        return false;
    }

    @Override
    public void reset() {
        for (int i = 0; i < mSelectableViews.size(); i++) {
            mSelectableViews.get(i).setSelected(false);
        }
        if (!setPosition(mDefaultPosition) && mDefaultPosition != Integer.MIN_VALUE) {
            for (int i = 0; i < mSelectableViews.size(); i++) {
                if (i != mDefaultPosition && isSelectableItem(i)) {
                    setPosition(i);
                    return;
                }
            }
        }
    }

    boolean isAutocompleteListSelected() {
        SelectableView selectedView = getSelectedView();
        return selectedView.isAutocompleteList() && selectedView.isVisible();
    }

    @Override
    protected int getItemCount() {
        return mSelectableViews.size();
    }

    @Override
    protected boolean isSelectableItem(int position) {
        return mSelectableViews.get(position).isVisible();
    }

    @Override
    protected boolean setPosition(int newPosition) {
        boolean result = super.setPosition(newPosition);
        if (result && mOnSelectionChanged != null) {
            mOnSelectionChanged.run();
        }
        return result;
    }

    @Override
    protected void setItemState(int position, boolean isSelected) {
        if (position < 0 || position >= mSelectableViews.size()) return;
        mSelectableViews.get(position).setSelected(isSelected);
    }

    @TraversalMode
    int getSelectionModeForTesting() {
        return mMode;
    }
}
