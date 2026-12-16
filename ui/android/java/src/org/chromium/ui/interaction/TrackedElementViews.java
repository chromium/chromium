// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.ui.interaction;

import android.app.Activity;
import android.graphics.Rect;
import android.view.View;
import android.view.ViewParent;

import org.chromium.base.ContextUtils;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.ui.R;

/**
 * Implements {@link TrackedElement} for Android Views.
 *
 * <p>Use {@link #setTrackedElementIdentifier()} to set an identifier on an Android `View`. This
 * will automatically generate the tracked element once the element is attached to the hierarchy.
 */
@NullMarked
public class TrackedElementViews extends TrackedElement
        implements
        // Used to determine when the attached view is added to or removed from the
        // View hierarchy. This will trigger [de]registration on the tracker.
        View.OnAttachStateChangeListener {

    private final View mView;

    /**
     * Constructor.
     *
     * <p>Attaches to `view` via `R.id.view_tracked_element` and assigns `initialNativeIdentifier`.
     */
    private TrackedElementViews(View view, String initialNativeIdentifier) {
        super(initialNativeIdentifier, null);
        mView = view;
        if (null != view.getTag(R.id.view_tracked_element)) {
            throw new IllegalStateException(
                    String.format(
                            "Unexpectedly found existing value associated with tag for element with"
                                    + " id %s",
                            initialNativeIdentifier));
        }
        view.setTag(R.id.view_tracked_element, this);
        if (canRegister()) {
            register();
            final String nativeId = getNativeIdentifier();
            if (!canRegister() || nativeId == null || !nativeId.equals(initialNativeIdentifier)) {
                throw new IllegalStateException(
                        "Element registration state was changed during registration.");
            }
        }
        view.addOnAttachStateChangeListener(this);
    }

    /**
     * Returns whether the specified Android Views visibility value be considered "visible" for
     * element tracking purposes?
     */
    private static boolean shouldConsiderVisible(int visibility) {
        // TODO(https://crbug.com/595594761): Currently, since we rely on layout, and
        // VISIBLE <=> INVISIBLE does not affect layout, only consider GONE to be "not visible".
        return visibility != View.GONE;
    }

    @Override
    protected @Nullable Activity getActivity() {
        // Try to get the `Activity` from the view's context. If that doesn't work, walk up the
        // view chain.
        Activity activity = ContextUtils.activityFromContext(mView.getContext());
        ViewParent parent = mView.getParent();
        while (activity == null && parent != null) {
            if (parent instanceof View parentView) {
                activity = ContextUtils.activityFromContext(parentView.getContext());
                if (activity != null) {
                    break;
                }
            }
            parent = parent.getParent();
        }
        return activity;
    }

    @Override
    protected boolean canRegister() {
        return mView.isAttachedToWindow() && getActivity() != null;
    }

    /** Gets the associated Android Views `View`. */
    public View getView() {
        return mView;
    }

    /** Returns the bounds of the associated `View` in the screen. */
    @Override
    public Rect getBoundsInScreen() {
        int[] location = new int[2];
        mView.getLocationOnScreen(location);
        // Rect is constructed as L-T-R-B.
        return new Rect(
                location[0],
                location[1],
                location[0] + mView.getWidth(),
                location[1] + mView.getHeight());
    }

    /**
     * Computes the visibility based on the attached `View` and its ancestor chain.
     *
     * <p>In tests, if visibility is being forced, this will not be called; see {@link
     * ElementTracker#setForceElementVisibilityForTesting}.
     *
     * <p>TODO(https://crbug.com/595594761): Does not (yet) consider window visibility.
     */
    @Override
    public boolean computeFrameworkVisibility() {
        if (!shouldConsiderVisible(mView.getVisibility())) {
            return false;
        }
        for (ViewParent parent = mView.getParent(); parent != null; parent = parent.getParent()) {
            if (parent instanceof View) {
                final View currentView = (View) parent;
                if (!shouldConsiderVisible(currentView.getVisibility())) {
                    return false;
                }
            }
        }
        return true;
    }

    /** Views cannot be registered until they are attached to a window. */
    @Override
    public void onViewAttachedToWindow(View view) {
        assert view == mView;
        if (getNativeIdentifier() != null) {
            // It is assumed that when a view is attached to a window it has a valid Activity.
            // If that's not a valid assumption, this will catch it.
            assert canRegister();
            register();
        }
    }

    /** Views that are not attached to a window are not registered. */
    @Override
    public void onViewDetachedFromWindow(View view) {
        assert view == mView;
        unregister();
    }

    // The following methods may end up being package-internal as they will likely
    // only be needed by the tracker itself.

    /**
     * Gets the element associated with the specified view, or null if none.
     *
     * <p>The element returned may not be registered with the tracker if it has no native identifier
     * or if it is not in the Views hierarchy.
     */
    public static @Nullable TrackedElementViews getFromView(@Nullable View view) {
        if (view != null) {
            Object tag = view.getTag(R.id.view_tracked_element);
            if (tag instanceof TrackedElementViews) {
                return (TrackedElementViews) tag;
            }
        }
        return null;
    }

    /**
     * Sets the native identifier, which is the string name of a C++ `ElementIdentifier`. If the
     * identifier is null, clears the identifier instead. May create a new `TrackedElementViews`.
     *
     * <p>See `browser_element_identifiers.h` for a partial list of native identifiers.
     *
     * <p>Usage note: Calling this from the `onAttachedToWindow()` method of a custom `View`
     * implementation may generate an error. In general, you want to assign an identifier to a
     * `View` during setup/surface creation (and leave it there permanently), rather than
     * dynamically in response to UI events.
     */
    public static void setTrackedElementIdentifier(View view, @Nullable String nativeIdentifier) {
        TrackedElement trackedElement = getFromView(view);
        if (trackedElement != null) {
            trackedElement.setNativeIdentifier(nativeIdentifier);
            return;
        }

        if (nativeIdentifier != null) {
            new TrackedElementViews(view, nativeIdentifier);
        }
    }

    /**
     * Sends an "activated" event on `view` if it is valid and has an identifier associated with it.
     * (Convenience method; returns true if the event is sent.)
     */
    public static boolean maybeSendActivatedEvent(@Nullable View view) {
        if (view != null) {
            TrackedElement trackedElement = getFromView(view);
            if (trackedElement != null) {
                trackedElement.sendActivatedEvent();
                return true;
            }
        }
        return false;
    }

    /**
     * Sends custom `event` on `view` if it is valid and has an identifier associated with it.
     * (Convenience method; returns true if the event is sent.)
     */
    public static boolean maybeSendCustomEvent(@Nullable View view, String event) {
        if (view != null) {
            TrackedElement trackedElement = getFromView(view);
            if (trackedElement != null) {
                trackedElement.sendCustomEvent(event);
                return true;
            }
        }
        return false;
    }

    /** Simulate a click on the view; it must be clickable. */
    @Override
    public boolean clickForTesting(boolean forceVisible) {
        if (!forceVisible && (!mView.isClickable() || !mView.isEnabled())) {
            return false;
        }
        return mView.performClick();
    }
}
