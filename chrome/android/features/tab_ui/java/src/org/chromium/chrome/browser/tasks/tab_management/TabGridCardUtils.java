// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tasks.tab_management;

import android.content.Context;
import android.graphics.Bitmap;
import android.graphics.Matrix;
import android.graphics.drawable.BitmapDrawable;
import android.graphics.drawable.Drawable;
import android.util.Size;
import android.widget.ImageView;
import android.widget.ImageView.ScaleType;

import org.chromium.base.DeviceInfo;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.browser_controls.BrowserControlsStateProvider;
import org.chromium.chrome.browser.tab_ui.TabCardThemeUtil;
import org.chromium.chrome.tab_ui.R;
import org.chromium.ui.display.DisplayUtil;

/** Utility methods for computing tab grid card dimensions and thumbnail matrix scaling. */
@NullMarked
public class TabGridCardUtils {
    private TabGridCardUtils() {}

    /**
     * Derives grid card height based on width, expected thumbnail aspect ratio, and margins.
     *
     * @param cardWidthPx Width of the card.
     * @param context Context used to derive view margins.
     * @param browserControlsStateProvider Provider for getting browser controls height.
     * @return Computed card height.
     */
    public static int deriveGridCardHeight(
            int cardWidthPx,
            Context context,
            BrowserControlsStateProvider browserControlsStateProvider) {
        float aspectRatio =
                TabCardThemeUtil.getTabThumbnailAspectRatio(context, browserControlsStateProvider);
        int thumbnailHeight = (int) ((cardWidthPx - getThumbnailWidthDiff(context)) / aspectRatio);
        return thumbnailHeight + getThumbnailHeightDiff(context);
    }

    /**
     * Derives grid card width based on height, expected thumbnail aspect ratio, and margins.
     *
     * @param cardHeightPx Height of the card.
     * @param context Context used to derive view margins.
     * @param browserControlsStateProvider Provider for getting browser controls height.
     * @return Computed card width.
     */
    public static int deriveGridCardWidth(
            int cardHeightPx,
            Context context,
            BrowserControlsStateProvider browserControlsStateProvider) {
        float aspectRatio =
                TabCardThemeUtil.getTabThumbnailAspectRatio(context, browserControlsStateProvider);
        int thumbnailWidth = (int) ((cardHeightPx - getThumbnailHeightDiff(context)) * aspectRatio);
        return thumbnailWidth + getThumbnailWidthDiff(context);
    }

    /**
     * Derives thumbnail size based on parent card size.
     *
     * @param gridCardSize Size of parent card.
     * @param context Context used to derive view margins.
     * @return Computed width and height of thumbnail.
     */
    public static Size deriveThumbnailSize(Size gridCardSize, Context context) {
        int thumbnailWidth = gridCardSize.getWidth() - getThumbnailWidthDiff(context);
        int thumbnailHeight = gridCardSize.getHeight() - getThumbnailHeightDiff(context);
        return new Size(thumbnailWidth, thumbnailHeight);
    }

    /**
     * Updates the {@link Drawable} and {@link Matrix} of an {@link ImageView}. Scales the drawable
     * by a matrix to cover the larger of the two dimensions of {@code destinationSize}, then aligns
     * it to top-center.
     *
     * @param view The {@link ImageView} to update.
     * @param drawable The {@link Drawable} to set in the view and scale.
     * @param destinationSize The desired {@link Size} of the drawable.
     */
    public static void setDrawableAndUpdateImageMatrix(
            ImageView view, Drawable drawable, @Nullable Size destinationSize) {
        if (DeviceInfo.isAutomotive()) {
            if (drawable instanceof BitmapDrawable bitmapDrawable) {
                Bitmap bitmap = bitmapDrawable.getBitmap();
                assert bitmap != null;
                bitmap.setDensity(
                        DisplayUtil.getUiDensityForAutomotive(
                                view.getContext(), bitmap.getDensity()));
            }
        }
        view.setImageDrawable(drawable);
        int newWidth = destinationSize == null ? 0 : destinationSize.getWidth();
        int newHeight = destinationSize == null ? 0 : destinationSize.getHeight();
        if (newWidth <= 0
                || newHeight <= 0
                || (newWidth == drawable.getIntrinsicWidth()
                        && newHeight == drawable.getIntrinsicHeight())) {
            view.setScaleType(ScaleType.FIT_CENTER);
            return;
        }

        Matrix matrix = new Matrix();
        float scale =
                Math.max(
                        (float) newWidth / drawable.getIntrinsicWidth(),
                        (float) newHeight / drawable.getIntrinsicHeight());
        matrix.setScale(scale, scale);

        /*
         * Bitmap is top-left aligned by default. Translate the image so it sits centered on the
         * horizontal axis: |destination width - scaled width| is the width outside the view
         * bounds, so shift left by half of that distance.
         */
        int xOffset = (int) ((newWidth - (drawable.getIntrinsicWidth() * scale)) / 2);
        matrix.postTranslate(xOffset, 0);

        view.setScaleType(ScaleType.MATRIX);
        view.setImageMatrix(matrix);
    }

    private static int getThumbnailHeightDiff(Context context) {
        int tabGridCardMargin = (int) TabUiThemeProvider.getTabGridCardMargin(context);
        int thumbnailMargin =
                (int) context.getResources().getDimension(R.dimen.tab_grid_card_thumbnail_margin);
        int heightMargins = (2 * tabGridCardMargin) + thumbnailMargin;
        int titleHeight =
                (int) context.getResources().getDimension(R.dimen.tab_grid_card_header_height);
        return titleHeight + heightMargins;
    }

    private static int getThumbnailWidthDiff(Context context) {
        int tabGridCardMargin = (int) TabUiThemeProvider.getTabGridCardMargin(context);
        int thumbnailMargin =
                (int) context.getResources().getDimension(R.dimen.tab_grid_card_thumbnail_margin);
        return 2 * (tabGridCardMargin + thumbnailMargin);
    }
}
