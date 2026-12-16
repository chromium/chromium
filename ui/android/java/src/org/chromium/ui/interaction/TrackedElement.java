// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.ui.interaction;

import android.app.Activity;
import android.graphics.Rect;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;

/**
 * Base class for an object which represents a UI element tracked by {@link ElementTracker}. These
 * are mirrored on the C++ side by `TrackedElementAndroid`.
 */
@NullMarked
public abstract class TrackedElement {
    private boolean mVisible;
    private @Nullable String mNativeIdentifier;
    private final String mSecondaryIdentifier;

    /**
     * This is the window tree ID associated with this element, or {@link WindowTreeId#INVALID_ID}
     * if none.
     *
     * <p>Elements associated with the same browser or app window ideally have the same
     * `ui::ElementContext` in C++; elements associated with different windows ideally have
     * different values. This value is mapped to `ui:ElementContext` on the C++ side.
     */
    private @WindowTreeId long mWindowTreeId;

    // Provides a large number of unique secondary identifiers. Because this is static, the counter
    // is shared by all possible elements.
    private static long sDefaultSecondaryIdentifierCounter;

    /**
     * Returns the `Activity` associated with this element. This is used to choose a window tree ID.
     */
    protected abstract @Nullable Activity getActivity();

    /**
     * Register with the tracker. Should be called when the element is in a display hierarchy and
     * has an element identifier.
     */
    protected void register() {
        // Because the context of an element may not be the root activity (due to wrapped and
        // themed contexts), try to unwrap any context we get.
        final Activity activity = getActivity();
        if (activity == null) {
            throw new IllegalStateException("Cannot register an element without an activity.");
        }
        ElementTracker.getInstance().registerElement(this, activity);
    }

    /**
     * Unregister from the tracker. Should be called when the element is removed or destroyed or has
     * its identifier changed (if the new identifier is valid, it should re-register).
     */
    protected boolean unregister() {
        return ElementTracker.getInstance().unregisterElement(this);
    }

    /**
     * Determines whether the element can be registered. Typically associated with presence in a UI
     * hierarchy.
     */
    protected boolean canRegister() {
        return getActivity() != null;
    }

    /**
     * Changes the native identifier; this is the string name of the C++ `ElementIdentifier`
     * associated with this element.
     *
     * <p>Setting to anything other than the current identifier will unregister the element, then
     * (if the new identifier is not null) re-register the element.
     *
     * <p>See `browser_element_identifiers.h` for a partial list of native identifiers.
     */
    protected void setNativeIdentifier(@Nullable String nativeIdentifier) {
        final String oldIdentifier = mNativeIdentifier;
        if (nativeIdentifier == null) {
            if (oldIdentifier != null) {
                unregister();
                mNativeIdentifier = null;
            }
            return;
        }

        if (nativeIdentifier.isEmpty()) {
            throw new IllegalArgumentException("Native identifier cannot be empty.");
        }

        if (nativeIdentifier.equals(oldIdentifier)) {
            return;
        }

        final boolean reRegister = unregister() || mNativeIdentifier == null;
        mNativeIdentifier = nativeIdentifier;
        if (canRegister() && reRegister) {
            register();
        }
    }

    /**
     * Constructor.
     *
     * @param initialNativeIdentifier the string name of the `ElementIdentifier` assigned to this
     *     element.
     * @param secondaryIdentifier the secondary identifier; defaults to a unique, auto-incrementing
     *     value.
     */
    protected TrackedElement(String initialNativeIdentifier, @Nullable String secondaryIdentifier) {
        assert !initialNativeIdentifier.isEmpty();
        assert secondaryIdentifier == null || !secondaryIdentifier.isEmpty();
        mNativeIdentifier = initialNativeIdentifier;
        mSecondaryIdentifier =
                secondaryIdentifier != null
                        ? secondaryIdentifier
                        : "android:" + Long.toString(++sDefaultSecondaryIdentifierCounter);
    }

    /** Call if the visibility of the underlying UI object may have changed. */
    protected void maybeUpdateVisibility() {
        ElementTracker.getInstance().maybeUpdateVisibility(this);
    }

    /**
     * Computes and returns the visibility of the UI element based on its implementation. Default is
     * true.
     *
     * <p>In tests, if visibility is being forced, this will not be called; see {@link
     * ElementTracker#setForceElementVisibilityForTesting}.
     */
    protected boolean computeFrameworkVisibility() {
        return true;
    }

    /** Compute the bounds of the element. */
    public Rect getBoundsInScreen() {
        return new Rect();
    }

    /** Is the UI element currently visible? */
    public boolean isVisible() {
        return mVisible;
    }

    /**
     * Sets the UI element to visible. Only used by the tracker itself after it has queried {@link
     * #computeFrameworkVisibility()}.
     */
    final void setVisible(boolean visible) {
        mVisible = visible;
    }

    /**
     * Sets the window tree ID. IDs are assigned by the tracker itself during registration and
     * cleared (to {@link WindowTreeId#INVALID_ID}) during un-registration.
     */
    final void setWindowTreeId(@WindowTreeId long windowTreeId) {
        mWindowTreeId = windowTreeId;
    }

    /**
     * Returns the native identifier; this is the string name of the C++ `ElementIdentifier`
     * associated with this element.
     *
     * <p>See `browser_element_identifiers.h` for a partial list.
     */
    public @Nullable String getNativeIdentifier() {
        return mNativeIdentifier;
    }

    /**
     * Returns the secondary identifier, which should be unique across all elements in the system.
     */
    public String getSecondaryIdentifier() {
        return mSecondaryIdentifier;
    }

    /** Returns the window tree ID; {@link WindowTreeId#INVALID_ID} means none. */
    public @WindowTreeId long getWindowTreeId() {
        return mWindowTreeId;
    }

    /**
     * Notifies that the element was "activated" which is typically clicked for things like buttons.
     */
    public void sendActivatedEvent() {
        ElementTracker.getInstance().notifyActivated(this);
    }

    /**
     * Notifies that a custom event has occurred on the element.
     *
     * <p>The event is the string name of the corresponding C++ `CustomElementEventType`.
     */
    public void sendCustomEvent(String event) {
        ElementTracker.getInstance().notifyCustomEvent(this, event);
    }

    /**
     * Simulate a click on the element. If `forceVisible` is true, things like visibility, enabled
     * state, etc. will not be considered.
     */
    public boolean clickForTesting(boolean forceVisible) {
        return false;
    }
}
