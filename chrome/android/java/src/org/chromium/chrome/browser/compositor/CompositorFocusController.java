// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.compositor;

import static org.chromium.build.NullUtil.assumeNonNull;
import static org.chromium.ui.accessibility.KeyboardFocusUtil.setFocus;
import static org.chromium.ui.base.KeyNavigationUtil.isButtonActivate;
import static org.chromium.ui.base.KeyNavigationUtil.isMoveFocusBackward;
import static org.chromium.ui.base.KeyNavigationUtil.isMoveFocusForward;

import android.graphics.Rect;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.View;
import android.view.ViewGroup;
import android.view.accessibility.AccessibilityEvent;

import androidx.core.view.ViewCompat;

import org.chromium.build.annotations.EnsuresNonNullIf;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.compositor.layouts.LayoutManagerHost;
import org.chromium.chrome.browser.compositor.layouts.LayoutManagerImpl;
import org.chromium.chrome.browser.layouts.SceneOverlay;
import org.chromium.chrome.browser.layouts.components.VirtualView;
import org.chromium.ui.util.MotionEventUtils;

import java.util.ArrayList;
import java.util.List;
import java.util.function.BooleanSupplier;
import java.util.function.Supplier;

/**
 * Manages Android accessibility and keyboard focus for {@link VirtualView} items rendered on the
 * compositor canvas on behalf of {@link CompositorViewHolder}.
 */
@NullMarked
final class CompositorFocusController {
    private final ViewGroup mHostView;
    private final LayoutManagerHost mLayoutManagerHost;
    private final Supplier<@Nullable LayoutManagerImpl> mLayoutManagerSupplier;
    private final BooleanSupplier mIsNativeInitialized;
    private final BooleanSupplier mCanBeFocusable;

    private @Nullable View mAccessibilityView;
    private @Nullable CompositorAccessibilityProvider mCompositorAccessibilityProvider;

    /** The index of the {@link VirtualView} that has keyboard focus. */
    private int mKeyboardFocusIndex = Integer.MIN_VALUE;

    /** Which {@link SceneOverlay} currently holds the keyboard focus, or null. */
    private @Nullable SceneOverlay mSceneOverlay;

    CompositorFocusController(
            ViewGroup hostView,
            LayoutManagerHost layoutManagerHost,
            Supplier<@Nullable LayoutManagerImpl> layoutManagerSupplier,
            BooleanSupplier isNativeInitialized,
            BooleanSupplier canBeFocusable) {
        mHostView = hostView;
        mLayoutManagerHost = layoutManagerHost;
        mLayoutManagerSupplier = layoutManagerSupplier;
        mIsNativeInitialized = isNativeInitialized;
        mCanBeFocusable = canBeFocusable;
    }

    /**
     * Instantiates an accessibility view as a child of the host view and installs {@link
     * CompositorAccessibilityProvider} on it if not already installed.
     */
    void installAccessibilityProvider() {
        if (mCompositorAccessibilityProvider != null) return;

        mAccessibilityView =
                new View(mHostView.getContext()) {
                    boolean mIsCheckingForVirtualViews;
                    final List<VirtualView> mVirtualViews = new ArrayList<>();

                    /**
                     * Checks if there are any a11y focusable VirtualViews. If there are, set the
                     * view to be View.IMPORTANT_FOR_ACCESSIBILITY_AUTO (and therefore return true).
                     * If there are not, set the view to be View.IMPORTANT_FOR_ACCESSIBILITY_NO (and
                     * therefore return false).
                     *
                     * @return Whether or not the view should be a11y focusable.
                     */
                    @Override
                    public boolean isImportantForAccessibility() {
                        if (mIsNativeInitialized.getAsBoolean() && !mIsCheckingForVirtualViews) {
                            mIsCheckingForVirtualViews = true;
                            mVirtualViews.clear();
                            assumeNonNull(mLayoutManagerSupplier.get())
                                    .getVirtualViews(mVirtualViews);
                            int importantForAccessibility =
                                    mVirtualViews.isEmpty()
                                            ? View.IMPORTANT_FOR_ACCESSIBILITY_NO
                                            : View.IMPORTANT_FOR_ACCESSIBILITY_AUTO;
                            if (getImportantForAccessibility() != importantForAccessibility) {
                                setImportantForAccessibility(importantForAccessibility);
                                sendAccessibilityEvent(
                                        AccessibilityEvent.TYPE_WINDOW_CONTENT_CHANGED);
                            }
                            mIsCheckingForVirtualViews = false;
                        }

                        return super.isImportantForAccessibility();
                    }

                    @Override
                    public void onFocusChanged(
                            boolean gainFocus,
                            int direction,
                            @Nullable Rect previouslyFocusedRect) {
                        super.onFocusChanged(gainFocus, direction, previouslyFocusedRect);
                        // Clear focus ring indicators.
                        if (!gainFocus) resetKeyboardFocus();
                    }
                };
        mHostView.addView(mAccessibilityView);
        mCompositorAccessibilityProvider =
                new CompositorAccessibilityProvider(mAccessibilityView, mLayoutManagerSupplier);
        ViewCompat.setAccessibilityDelegate(mAccessibilityView, mCompositorAccessibilityProvider);
    }

    /** Removes the accessibility node provider from the host view, if installed. */
    void removeAccessibilityProvider() {
        if (mCompositorAccessibilityProvider == null) return;

        assumeNonNull(mAccessibilityView);
        mAccessibilityView.setAccessibilityDelegate(null);
        mCompositorAccessibilityProvider = null;
        mHostView.removeView(mAccessibilityView);
        mAccessibilityView = null;
    }

    /** Invalidates the root of the accessibility node provider, if installed. */
    void invalidateAccessibilityProvider() {
        if (mCompositorAccessibilityProvider != null) {
            mCompositorAccessibilityProvider.invalidateRoot();
        }
    }

    /**
     * Dispatches a hover event to the accessibility node provider, if installed.
     *
     * @see View#dispatchHoverEvent(MotionEvent)
     */
    boolean dispatchHoverEvent(MotionEvent e) {
        return mCompositorAccessibilityProvider != null
                && mCompositorAccessibilityProvider.dispatchHoverEvent(e);
    }

    /** Clears keyboard focus from the current {@link SceneOverlay}. */
    void resetKeyboardFocus() {
        if (mSceneOverlay == null && mKeyboardFocusIndex == Integer.MIN_VALUE) return;
        mKeyboardFocusIndex = Integer.MIN_VALUE;
        updateKeyboardFocus(getVirtualViewsForCurrentSceneOverlay());
        mSceneOverlay = null;
    }

    /** Requests keyboard focus for the first virtual view in {@code sceneOverlay}. */
    void requestKeyboardFocus(SceneOverlay sceneOverlay) {
        mSceneOverlay = sceneOverlay;
        mKeyboardFocusIndex = 0;
        updateKeyboardFocus(getVirtualViewsForCurrentSceneOverlay());
    }

    /** Requests keyboard focus for {@code view} within {@code sceneOverlay}. */
    void requestKeyboardFocus(SceneOverlay sceneOverlay, VirtualView view) {
        mSceneOverlay = sceneOverlay;
        mKeyboardFocusIndex = 0; // Focus on the first item by default
        List<VirtualView> virtualViews = getVirtualViewsForCurrentSceneOverlay();
        for (int i = 0; i < virtualViews.size(); i++) {
            if (view.equals(virtualViews.get(i))) {
                mKeyboardFocusIndex = i;
                break;
            }
        }
        updateKeyboardFocus(virtualViews);
    }

    /** Returns whether {@code sceneOverlay} currently holds keyboard focus. */
    boolean containsKeyboardFocus(SceneOverlay sceneOverlay) {
        return sceneOverlay.equals(mSceneOverlay)
                && (isA11ySetUp() ? mAccessibilityView.hasFocus() : mHostView.hasFocus());
    }

    /**
     * Handles keyboard navigation and activation events for the focused {@link SceneOverlay}.
     *
     * @see View#dispatchKeyEvent(KeyEvent)
     */
    boolean dispatchKeyEvent(KeyEvent event) {
        // If mSceneOverlay == null, i.e. we're not handling keyboard focus, return early.
        if (mSceneOverlay == null) return false;

        // If the event is not one of the ones we need to process, return early.
        // Returning early allows us to avoid getting the list of virtual views.
        boolean isMoveFocusForward = isMoveFocusForward(event);
        boolean isMoveFocusBackward = !isMoveFocusForward && isMoveFocusBackward(event);
        boolean isButtonActivate =
                !isMoveFocusForward && !isMoveFocusBackward && isButtonActivate(event);
        if (!isMoveFocusForward && !isMoveFocusBackward && !isButtonActivate) {
            return false;
        }

        List<VirtualView> keyboardFocusableViews = getVirtualViewsForCurrentSceneOverlay();
        int keyboardFocusableViewCount = keyboardFocusableViews.size();

        if (isMoveFocusForward) {
            mKeyboardFocusIndex++;
            if (mKeyboardFocusIndex >= keyboardFocusableViewCount) {
                mKeyboardFocusIndex = 0;
            }
            updateKeyboardFocus(keyboardFocusableViews);
            return true;
        }

        if (isMoveFocusBackward) {
            mKeyboardFocusIndex--;
            if (mKeyboardFocusIndex < 0) {
                mKeyboardFocusIndex = keyboardFocusableViewCount - 1;
            }
            updateKeyboardFocus(keyboardFocusableViews);
            return true;
        }

        if (isButtonActivate
                && 0 <= mKeyboardFocusIndex
                && mKeyboardFocusIndex < keyboardFocusableViewCount) {
            keyboardFocusableViews
                    .get(mKeyboardFocusIndex)
                    .handleClick(
                            LayoutManagerImpl.time(),
                            MotionEventUtils.MOTION_EVENT_BUTTON_NONE,
                            event.getMetaState());
            return true;
        }

        return false;
    }

    /** Returns the accessibility view, or null if not installed. */
    @Nullable View getAccessibilityViewForTesting() {
        return mAccessibilityView;
    }

    /** Requests keyboard focus for the {@link VirtualView} at mKeyboardFocusIndex. */
    private void updateKeyboardFocus(List<VirtualView> virtualViews) {
        // Always update the rendering of the virtual views.
        for (int i = 0; i < virtualViews.size(); i++) {
            virtualViews.get(i).setKeyboardFocused(i == mKeyboardFocusIndex);
        }
        mLayoutManagerHost.requestRender();

        // If index is invalid, return early.
        if (mKeyboardFocusIndex < 0 || virtualViews.size() <= mKeyboardFocusIndex) return;

        if (isA11ySetUp()) {
            // If a11y is set up, mAccessibilityView needs to hold keyboard focus.
            // mCompositorAccessibilityProvider.requestKeyboardFocusForVirtualView will fail
            // otherwise.
            if (!mAccessibilityView.hasFocus()) mAccessibilityView.requestFocus();

            // We must manually change the accessibility focus to keep it aligned with the
            // input/keyboard focus. We do this before moving the keyboard focus because otherwise
            // TalkBack does not honor the request for unknown reasons.
            mCompositorAccessibilityProvider.sendEventForVirtualView(
                    mKeyboardFocusIndex, AccessibilityEvent.TYPE_VIEW_ACCESSIBILITY_FOCUSED);
            mCompositorAccessibilityProvider.requestKeyboardFocusForVirtualView(
                    mKeyboardFocusIndex);
        } else {
            // If a11y is not set up, mHostView needs to hold the keyboard focus so that it can
            // respond to key events.
            if (!mHostView.hasFocus()) {
                // Manually make the host focusable, even if it usually wouldn't be.
                mHostView.setFocusable(true);
                setFocus(mHostView);
                // Then reset focusability (focus stays on the element).
                mHostView.setFocusable(mCanBeFocusable.getAsBoolean());
            }
        }
    }

    /**
     * @return Whether a11y is set up.
     */
    @EnsuresNonNullIf({"mCompositorAccessibilityProvider", "mAccessibilityView"})
    private boolean isA11ySetUp() {
        return mCompositorAccessibilityProvider != null && mAccessibilityView != null;
    }

    /**
     * @return The visible virtual views belonging to the currently-focused {@link SceneOverlay}.
     */
    private List<VirtualView> getVirtualViewsForCurrentSceneOverlay() {
        if (mSceneOverlay == null) return List.of();
        List<VirtualView> virtualViews = new ArrayList<>();
        mSceneOverlay.getVirtualViews(virtualViews);
        return virtualViews;
    }
}
