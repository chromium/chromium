// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.ttc;

import android.animation.Animator;
import android.animation.AnimatorListenerAdapter;
import android.animation.ValueAnimator;
import android.content.Context;
import android.content.res.Resources;
import android.graphics.Color;
import android.graphics.drawable.Drawable;
import android.graphics.drawable.GradientDrawable;
import android.view.View;
import android.view.ViewOverlay;

import androidx.annotation.VisibleForTesting;

import org.jni_zero.CalledByNative;
import org.jni_zero.JNINamespace;

import org.chromium.base.ThreadUtils;
import org.chromium.build.annotations.NullMarked;
import org.chromium.components.browser_ui.styles.SemanticColorUtils;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.ui.interpolators.Interpolators;

/**
 * Briefly shows a ring where the user is taken to be pointing, so that they can see what the
 * model's answer is about. The ring is drawn in the overlay of the view that holds the page, so it
 * takes neither input nor focus and changes no layout. It fades out by itself.
 */
@JNINamespace("ttc")
@NullMarked
final class TtcPointerMark {
    // The ring is there for long enough to be noticed, then fades. The same as on desktop, in
    // chrome/browser/ui/views/ttc/pointer_mark.cc. The ring's size is in dimens.xml.
    @VisibleForTesting static final long HOLD_DURATION_MS = 400;
    @VisibleForTesting static final long FADE_DURATION_MS = 400;

    private TtcPointerMark() {}

    /**
     * Shows a ring in {@code container}, the view that holds a page in {@code window}.
     *
     * @param centerXPx The ring's center, in the container's own pixels.
     * @param centerYPx See {@code centerXPx}.
     */
    @CalledByNative
    private static void show(View container, WindowAndroid window, int centerXPx, int centerYPx) {
        // Not the container's context: that one is the application's, which has neither the
        // activity's colors nor, on another display, its density.
        Context context = window.getContext().get();
        if (context == null) return;
        showRing(container, context, centerXPx, centerYPx);
    }

    /**
     * Shows a ring in {@code container}, with the colors and the density of {@code context}.
     *
     * @return The ring, which is in the container's overlay until it has faded out.
     */
    @VisibleForTesting
    static Drawable showRing(View container, Context context, int centerXPx, int centerYPx) {
        ThreadUtils.assertOnUiThread();
        Resources resources = context.getResources();
        int radius = resources.getDimensionPixelSize(R.dimen.ttc_pointer_mark_diameter) / 2;
        GradientDrawable ring = new GradientDrawable();
        ring.setShape(GradientDrawable.OVAL);
        ring.setColor(Color.TRANSPARENT);
        ring.setStroke(
                resources.getDimensionPixelSize(R.dimen.ttc_pointer_mark_stroke_width),
                SemanticColorUtils.getColorPrimary(context));
        ring.setBounds(
                centerXPx - radius, centerYPx - radius, centerXPx + radius, centerYPx + radius);
        ViewOverlay overlay = container.getOverlay();
        overlay.add(ring);

        ValueAnimator fade = ValueAnimator.ofInt(255, 0);
        fade.setDuration(FADE_DURATION_MS);
        fade.setInterpolator(Interpolators.LINEAR_INTERPOLATOR);
        fade.addUpdateListener(animation -> ring.setAlpha((int) animation.getAnimatedValue()));
        fade.addListener(
                new AnimatorListenerAdapter() {
                    @Override
                    public void onAnimationEnd(Animator animation) {
                        overlay.remove(ring);
                    }
                });
        // Not the animator's start delay: that one is cut to nothing, along with the fade, when
        // the system's animations are off, and the ring would never be seen.
        ThreadUtils.postOnUiThreadDelayed(fade::start, HOLD_DURATION_MS);
        return ring;
    }
}
