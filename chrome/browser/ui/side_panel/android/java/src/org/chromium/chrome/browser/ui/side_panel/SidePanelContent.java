// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.ui.side_panel;

import android.graphics.drawable.Drawable;
import android.view.View;

import org.chromium.base.supplier.NonNullObservableSupplier;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;

/** Content inside a side panel container. */
@NullMarked
public final class SidePanelContent {
    /** Lets side panel content handle back, e.g. to close an open menu in its web page. */
    public interface BackPressDelegate {
        /** Returns whether the content wants to handle back. */
        NonNullObservableSupplier<Boolean> getBackPressStateSupplier();

        /**
         * Handles back. Only called while {@link #getBackPressStateSupplier()} is true.
         *
         * @return Whether back was handled. If not, the rest of the browser handles it.
         */
        boolean onBackPressed();
    }

    /**
     * The feature-specific View.
     *
     * <p>This View doesn't include any common UI provided by the container.
     */
    public final View mView;

    /** Whether to render a header (with title and close button). */
    public final boolean mShowHeader;

    /** The optional representative icon shown at the start of the header. */
    public final @Nullable Drawable mIcon;

    /** The title of the side panel content, to be shown in the header. */
    public final @Nullable String mTitle;

    /** Handles back for the content, or null if the content doesn't. */
    public final @Nullable BackPressDelegate mBackPressDelegate;

    public SidePanelContent(
            View view,
            boolean showHeader,
            @Nullable Drawable icon,
            @Nullable String title,
            @Nullable BackPressDelegate backPressDelegate) {
        mView = view;
        mShowHeader = showHeader;
        mIcon = icon;
        mTitle = title;
        mBackPressDelegate = backPressDelegate;
    }
}
