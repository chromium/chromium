// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.toolbar.extensions;

import android.content.Context;
import android.content.res.Resources;
import android.graphics.Bitmap;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.ui.extensions.ExtensionsToolbarBridge;
import org.chromium.content_public.browser.WebContents;

/** A utility class for handling extension action icons. */
@NullMarked
public class ExtensionActionIconUtil {
    /**
     * Marks {@code bitmap} with {@code context}'s current display density so {@link
     * android.graphics.drawable.BitmapDrawable} does not rescale a native-rasterized bitmap against
     * Android's process-global default bitmap density (which can belong to a window on another
     * display).
     */
    static void applyWindowDensity(Context context, Bitmap bitmap) {
        bitmap.setDensity(context.getResources().getDisplayMetrics().densityDpi);
    }

    /**
     * Retrieves the icon for a given extension action with {@link ExtensionsToolbarBridge}.
     *
     * @param context The context to use for accessing resources.
     * @param extensionsToolbarBridge The JNI bridge to the extension actions.
     * @param actionId The ID of the extension action to get the icon for.
     * @param webContents The webContents of the tab.
     * @return The icon for the extension action.
     */
    @Nullable
    public static Bitmap getIcon(
            Context context,
            ExtensionsToolbarBridge extensionsToolbarBridge,
            String actionId,
            @Nullable WebContents webContents) {
        Resources resources = context.getResources();
        // The C++ rendering engine uses dp for its layout and size calculations. Derive dp
        // dimensions and scale factor from the same DisplayMetrics that BitmapDrawable will render
        // against so display transitions cannot produce a mismatched canvas size.
        float scaleFactor = resources.getDisplayMetrics().density;
        int widthDp =
                Math.round(
                        resources.getDimension(R.dimen.extension_action_icon_canvas_width)
                                / scaleFactor);
        int heightDp =
                Math.round(
                        resources.getDimension(R.dimen.extension_action_icon_canvas_height)
                                / scaleFactor);
        Bitmap icon =
                extensionsToolbarBridge.getIcon(
                        actionId, webContents, widthDp, heightDp, scaleFactor);
        if (icon != null) {
            applyWindowDensity(context, icon);
        }
        return icon;
    }
}
