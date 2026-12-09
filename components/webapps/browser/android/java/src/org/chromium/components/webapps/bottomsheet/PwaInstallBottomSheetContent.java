// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.components.webapps.bottomsheet;

import android.content.Context;
import android.view.View;

import androidx.annotation.StringRes;

import org.chromium.base.Callback;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetContent;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetType;
import org.chromium.components.webapps.R;

/**
 * The class handling the bottom sheet install for PWA installs. The UI is shown on construction
 * using the supplied BottomSheetController.
 */
@NullMarked
public class PwaInstallBottomSheetContent implements BottomSheetContent {
    private static final BottomSheetType ACTIVE_TYPE =
            new BottomSheetType.Builder().setUserInitiated(true).setModal(true).build();
    private static final BottomSheetType PASSIVE_TYPE =
            new BottomSheetType.Builder().setUserInitiated(false).setModal(true).build();

    /** The view for our bottom sheet. */
    private final PwaInstallBottomSheetView mView;

    /**
     * Callback invoked once when {@link BottomSheetContent#destroy()} permanently tears down this
     * sheet.
     */
    private @Nullable Callback<PwaInstallBottomSheetContent> mOnDestroy;

    /** This content's priority. */
    private @ContentPriority int mPriority = ContentPriority.LOW;

    public PwaInstallBottomSheetContent(
            PwaInstallBottomSheetView view,
            @Nullable Callback<PwaInstallBottomSheetContent> onDestroy) {
        mView = view;
        mOnDestroy = onDestroy;
    }

    public void setPriority(@ContentPriority int priority) {
        mPriority = priority;
    }

    // BottomSheetContent:

    @Override
    public View getContentView() {
        return mView.getContentView();
    }

    @Override
    public @Nullable View getToolbarView() {
        return null;
    }

    @Override
    public int getPeekHeight() {
        return mView.getPeekHeight();
    }

    @Override
    public float getFullHeightRatio() {
        return BottomSheetContent.HeightMode.WRAP_CONTENT;
    }

    @Override
    public int getVerticalScrollOffset() {
        return mView.getVerticalScrollOffset();
    }

    @Override
    public void destroy() {
        Callback<PwaInstallBottomSheetContent> onDestroy = mOnDestroy;
        mOnDestroy = null;
        if (onDestroy != null) {
            onDestroy.onResult(this);
        }
    }

    @Override
    public BottomSheetType getSheetType() {
        return mPriority == ContentPriority.HIGH ? ACTIVE_TYPE : PASSIVE_TYPE;
    }

    @Override
    public int getPriority() {
        return mPriority;
    }

    @Override
    public boolean swipeToDismissEnabled() {
        return true;
    }

    @Override
    public String getSheetContentDescription(Context context) {
        return context.getString(R.string.pwa_install_bottom_sheet_accessibility);
    }

    @Override
    public @StringRes int getSheetHalfHeightAccessibilityStringId() {
        return R.string.pwa_install_bottom_sheet_accessibility;
    }

    @Override
    public @StringRes int getSheetFullHeightAccessibilityStringId() {
        return R.string.pwa_install_bottom_sheet_accessibility;
    }

    @Override
    public @StringRes int getSheetClosedAccessibilityStringId() {
        return R.string.pwa_install_bottom_sheet_accessibility;
    }

    @Override
    public boolean showHandlebar() {
        return true;
    }
}
