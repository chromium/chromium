// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.support_lib_boundary;

import android.graphics.Color;
import android.webkit.WebView;

import androidx.annotation.IntDef;

import org.jspecify.annotations.NullMarked;

import java.lang.annotation.Retention;
import java.lang.annotation.RetentionPolicy;

/** Boundary interface for WebChromeClientCompat. */
@NullMarked
public interface WebChromeClientBoundaryInterface extends FeatureFlagHolderBoundaryInterface {
    @IntDef({ViewportFitType.AUTO, ViewportFitType.CONTAIN, ViewportFitType.COVER})
    @Retention(RetentionPolicy.SOURCE)
    @interface ViewportFitType {
        int AUTO = 0;
        int CONTAIN = 1;
        int COVER = 2;
    }

    /**
     * Screen orientation lock values matching W3C Screen Orientation Lock types, decoupled from
     * {@link android.content.pm.ActivityInfo} constants.
     */
    @IntDef({
        SCREEN_ORIENTATION_LOCK_PORTRAIT_PRIMARY,
        SCREEN_ORIENTATION_LOCK_PORTRAIT_SECONDARY,
        SCREEN_ORIENTATION_LOCK_LANDSCAPE_PRIMARY,
        SCREEN_ORIENTATION_LOCK_LANDSCAPE_SECONDARY,
        SCREEN_ORIENTATION_LOCK_PORTRAIT,
        SCREEN_ORIENTATION_LOCK_LANDSCAPE,
        SCREEN_ORIENTATION_LOCK_ANY,
    })
    @Retention(RetentionPolicy.SOURCE)
    @interface ScreenOrientationLock {}

    int SCREEN_ORIENTATION_LOCK_PORTRAIT_PRIMARY = 0;
    int SCREEN_ORIENTATION_LOCK_PORTRAIT_SECONDARY = 1;
    int SCREEN_ORIENTATION_LOCK_LANDSCAPE_PRIMARY = 2;
    int SCREEN_ORIENTATION_LOCK_LANDSCAPE_SECONDARY = 3;
    int SCREEN_ORIENTATION_LOCK_PORTRAIT = 4;
    int SCREEN_ORIENTATION_LOCK_LANDSCAPE = 5;
    int SCREEN_ORIENTATION_LOCK_ANY = 6;

    void onReceivedThemeColor(WebView view, Color color);

    default void onViewportFitChanged(WebView view, @ViewportFitType int viewportFit) {}

    boolean onRequestScreenOrientationLock(
            WebView view, @ScreenOrientationLock int requestedOrientation);

    void onRequestScreenOrientationUnlock(WebView view);
}
