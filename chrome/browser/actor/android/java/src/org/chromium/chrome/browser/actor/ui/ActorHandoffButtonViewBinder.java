// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.actor.ui;

import android.view.View;

import org.chromium.build.annotations.NullMarked;
import org.chromium.ui.modelutil.PropertyKey;
import org.chromium.ui.modelutil.PropertyModel;

/** Binds model properties to the "Take over task" button. */
@NullMarked
class ActorHandoffButtonViewBinder {
    /**
     * Binds a specific property to the view.
     *
     * @param model The property model.
     * @param button The button to bind to.
     * @param key The property key that changed.
     */
    public static void bind(PropertyModel model, View button, PropertyKey key) {
        if (key == ActorOverlayProperties.TAKE_OVER_TASK_BUTTON_VISIBLE
                || key == ActorOverlayProperties.VISIBLE) {
            boolean obscured = model.get(ActorOverlayProperties.TAKE_OVER_TASK_BUTTON_OBSCURED);
            // The button only shows with the overlay and when not obscured by a top banner.
            boolean visible =
                    model.get(ActorOverlayProperties.VISIBLE)
                            && model.get(ActorOverlayProperties.TAKE_OVER_TASK_BUTTON_VISIBLE)
                            && !obscured;
            int visibility = visible ? View.VISIBLE : View.GONE;
            if (button.getVisibility() != visibility) {
                button.animate().cancel();
                button.setAlpha(obscured ? 0f : 1f);
                button.setVisibility(visibility);
                invalidateParent(button);
            }
        } else if (key == ActorOverlayProperties.TAKE_OVER_TASK_BUTTON_OBSCURED) {
            boolean obscured = model.get(ActorOverlayProperties.TAKE_OVER_TASK_BUTTON_OBSCURED);
            updateInteractivity(button, obscured);
            button.animate().cancel();
            if (obscured) {
                if (button.isShown()) {
                    button.animate()
                            .alpha(0f)
                            .setDuration(animDuration(button))
                            .setUpdateListener(anim -> invalidateParent(button))
                            .withEndAction(() -> button.setVisibility(View.GONE));
                } else {
                    button.setAlpha(0f);
                    button.setVisibility(View.GONE);
                    invalidateParent(button);
                }
            } else {
                boolean shouldBeVisible =
                        model.get(ActorOverlayProperties.VISIBLE)
                                && model.get(ActorOverlayProperties.TAKE_OVER_TASK_BUTTON_VISIBLE);
                if (!shouldBeVisible) {
                    button.setAlpha(1f);
                    button.setVisibility(View.GONE);
                    invalidateParent(button);
                    return;
                }
                boolean parentShown = button.getParent() instanceof View parent && parent.isShown();
                if (button.isShown() || parentShown) {
                    button.setVisibility(View.VISIBLE);
                    button.animate()
                            .alpha(1f)
                            .setDuration(animDuration(button))
                            .setUpdateListener(anim -> invalidateParent(button))
                            .withEndAction(null);
                } else {
                    button.setVisibility(View.VISIBLE);
                    button.setAlpha(1f);
                }
            }
        } else if (key == ActorOverlayProperties.ON_TAKE_OVER_CLICK_LISTENER) {
            button.setOnClickListener(
                    model.get(ActorOverlayProperties.ON_TAKE_OVER_CLICK_LISTENER));
            // setOnClickListener() makes the button clickable again.
            updateInteractivity(
                    button, model.get(ActorOverlayProperties.TAKE_OVER_TASK_BUTTON_OBSCURED));
        }
    }

    private static int animDuration(View button) {
        return button.getResources().getInteger(android.R.integer.config_shortAnimTime);
    }

    // FloatingPillContainer paints the pill's glow in dispatchDraw(), so it must repaint per frame.
    private static void invalidateParent(View button) {
        if (button.getParent() instanceof View parent) {
            parent.invalidate();
        }
    }

    // A faded-out button must not take taps or accessibility focus that the user cannot see.
    private static void updateInteractivity(View button, boolean obscured) {
        button.setClickable(!obscured);
        button.setFocusable(!obscured);
        button.setImportantForAccessibility(
                obscured
                        ? View.IMPORTANT_FOR_ACCESSIBILITY_NO_HIDE_DESCENDANTS
                        : View.IMPORTANT_FOR_ACCESSIBILITY_AUTO);
    }
}
