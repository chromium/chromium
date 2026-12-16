// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.ui.interaction;

import android.app.Activity;
import android.graphics.Rect;
import android.view.View;
import android.view.ViewTreeObserver;
import android.view.ViewTreeObserver.OnGlobalLayoutListener;

import org.chromium.base.ObserverList;
import org.chromium.base.ThreadUtils;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;

import java.util.ArrayList;
import java.util.HashMap;
import java.util.HashSet;
import java.util.List;
import java.util.Map;
import java.util.Set;
import java.util.WeakHashMap;

/**
 * Class which maintains a lookup of known {@link TrackedElement}s.
 *
 * <p>This is linked to `ui::ElementTracker` on the C++ side via a JNI bridge. Currently, only
 * Java-based UI elements are tracked here.
 */
@NullMarked
public class ElementTracker
        // Used to check visibility of tracked views after a layout.
        implements OnGlobalLayoutListener {
    // Guaranteed to be non-null after any call to `getInstance()`, but can be cleared for tests.
    private static @Nullable ElementTracker sInstance;
    private static @WindowTreeId long sWindowTreeIdCounter;

    private final Set<TrackedElement> mRegisteredElements;
    private final Map<ViewTreeObserver, Set<TrackedElement>> mViewTreeObservers;
    private final Map<Activity, Long> mWindowTreeIds;
    private final ObserverList<ElementTrackerListener> mListeners;
    private final Map<String, Integer> mForceVisibility;

    // Set of elements which are being registered or unregistered.
    // Re-entrancy on the same element during registration/unregistration is prohibited.
    private final Set<TrackedElement> mRegisteringUnregistering;

    /**
     * Guards a block in which an element is being registered or unregistered using {@link
     * #mRegisteringUnregistering}.
     *
     * <p>If the element attempts to register/unregister re-entrantly, an exception is thrown.
     */
    private class ScopedRegisterUnregister implements AutoCloseable {
        private final TrackedElement mElement;

        public ScopedRegisterUnregister(TrackedElement element) {
            mElement = element;
            if (mRegisteringUnregistering.contains(element)) {
                throw new IllegalStateException(
                        String.format(
                                "Attempting to register/unregister element with id %s while"
                                        + " registering/unregistering the element.",
                                mElement.getNativeIdentifier()));
            }
            mRegisteringUnregistering.add(mElement);
        }

        @Override
        public void close() {
            mRegisteringUnregistering.remove(mElement);
        }
    }

    private ElementTracker() {
        mRegisteredElements = new HashSet<>();
        // Unlike the window tree ID lookup, this cannot currently be implemented with weak
        // references because we actively add and remove listeners to the ViewTreeObserver.
        mViewTreeObservers = new HashMap<>();
        // This is a weak hash map so that entries go away when their activities do.
        mWindowTreeIds = new WeakHashMap<>();
        mListeners = new ObserverList<>();
        mForceVisibility = new HashMap<>();
        mRegisteringUnregistering = new HashSet<>();
    }

    /**
     * Looks up `el` in the values in `map`, which is assumed to have a small number of entries. If
     * `el` is found, it is removed from the value set; if the value set is empty, the entry is
     * removed from `map` and the corresponding key is returned. If the element is not found or the
     * value set isn't empty, returns null instead.
     *
     * <p>This is used to clean up `mViewTreeObservers` and `mActivities` on element removal.
     */
    private static <T> @Nullable T maybeRemoveEntry(
            Map<T, Set<TrackedElement>> map, TrackedElement el) {
        T deadKey = null;
        for (var entry : map.entrySet()) {
            if (entry.getValue().remove(el)) {
                if (entry.getValue().isEmpty()) {
                    deadKey = entry.getKey();
                }
                break;
            }
        }
        if (deadKey != null) {
            map.remove(deadKey);
        }
        return deadKey;
    }

    /**
     * Maybe updates the visibility of `element` based on its current participation in the tree and
     * the visibility of it and its ancestors.
     */
    private void maybeUpdateVisibility(TrackedElement element, boolean isInTree) {
        final boolean wasVisible = element.isVisible();
        final boolean isVisible =
                isInTree
                        && (mForceVisibility.containsKey(element.getNativeIdentifier())
                                || element.computeFrameworkVisibility());
        if (isVisible != wasVisible) {
            element.setVisible(isVisible);
            notifyVisibilityChanged(element, isVisible);
        }
    }

    /** Sends a single visibility update to listeners. */
    private void notifyVisibilityChanged(TrackedElement element, boolean visible) {
        for (ElementTrackerListener listener : mListeners) {
            listener.onTrackedElementVisibilityChanged(element, visible);
        }
    }

    /**
     * Convenience method to update an element's visibility. Called internally when an element
     * believes its visibility may have changed.
     */
    void maybeUpdateVisibility(TrackedElement element) {
        assert mRegisteredElements.contains(element);
        maybeUpdateVisibility(element, /* isInTree= */ true);
    }

    /**
     * Currently, unless elements trigger visibility updates themselves, visibilities are updated on
     * global layout. This assumes that layout is triggered on visibility changes (which is not
     * always the case).
     *
     * <p>TODO(https://crbug.com/595594761): find a better/more consistent way to detect visibility
     * changes; ideally one which handles the `INVISIBLE` state correctly.
     */
    @Override
    public void onGlobalLayout() {
        // We need to avoid this interaction:
        // 1. Visibility event over JNI to C++.
        // 2. C++ code calls some other JNI.
        // 3. Other java code registers/unregisters an element.
        //
        // This can happen in specific situations, like a dialog going away in response to its
        // anchor element becoming non-visible; this is a common situation in desktop.
        //
        // TODO(https://crbug.com/595615059): this would be a great opportunity to batch up the
        // updates and send them all at once, which would also avoid the bad interaction mentioned
        // above.
        for (TrackedElement el : new ArrayList<>(mRegisteredElements)) {
            if (mRegisteredElements.contains(el)) {
                maybeUpdateVisibility(el, /* isInTree= */ true);
            }
        }
    }

    /** Gets the singleton instance of the tracker. */
    public static ElementTracker getInstance() {
        ThreadUtils.checkUiThread();
        if (sInstance == null) {
            sInstance = new ElementTracker();
        }
        return sInstance;
    }

    /**
     * Finds the specified element or returns null if not found.
     *
     * <p>If `requireVisible` is true and the element is no currently visible, will return null.
     *
     * <p>Note that this version of the method is somewhat expensive and is only used in tests and
     * in specific one-off situations (e.g. need to get the position of an element to anchor some UI
     * from the native side). If this becomes called more often, a separate secondary ID lookup is
     * probably warranted.
     */
    public @Nullable TrackedElement getElement(
            String nativeIdentifier, String secondaryIdentifier, boolean requireVisible) {
        for (TrackedElement el : mRegisteredElements) {
            if (nativeIdentifier.equals(el.getNativeIdentifier())
                    && secondaryIdentifier.equals(el.getSecondaryIdentifier())) {
                return !requireVisible || el.isVisible() ? el : null;
            }
        }
        return null;
    }

    /**
     * Returns a list of all matching elements with the given `nativeIdentifier`.
     *
     * <p>If `requireVisible` is true, only elements which are currently considered visible will be
     * returned; otherwise all known elements with the given identifier are returned.
     */
    public List<TrackedElement> getElements(String nativeIdentifier, boolean requireVisible) {
        List<TrackedElement> list = new ArrayList<>();
        for (TrackedElement el : mRegisteredElements) {
            if (nativeIdentifier.equals(el.getNativeIdentifier())) {
                if (!requireVisible || el.isVisible()) {
                    list.add(el);
                }
            }
        }
        return list;
    }

    /**
     * Returns the bounds of the element with the specified identifiers on the screen; if the
     * element is not visible returns an empty rect.
     */
    public Rect getElementBoundsInScreen(String nativeIdentifier, String secondaryIdentifier) {
        TrackedElement el = getElement(nativeIdentifier, secondaryIdentifier, true);
        return el != null ? el.getBoundsInScreen() : new Rect();
    }

    /**
     * Adds a listener. Typically used by the JNI proxy, but can also be used in tests. Do not add
     * arbitrary listeners.
     */
    public void addElementTrackerListener(ElementTrackerListener listener) {
        if (mListeners.hasObserver(listener)) {
            throw new IllegalStateException("Listener was added twice.");
        }
        mListeners.addObserver(listener);
        // Elements may have already been created.
        // Ensure that the current set of known elements is communicated.
        //
        // Because these are already known elements that have their visibility updated, there is
        // no need to send a separate visibility update.
        //
        // We *do* need to make a copy of the element set; see comments in {@link #onGlobalLayout}
        // above regarding re-entrancy.
        //
        // TODO(https://crbug.com/595615059): this would be a great opportunity to batch up the
        // updates and send them all at once, which would also avoid re-entrancy issues.
        for (TrackedElement el : new ArrayList<>(mRegisteredElements)) {
            if (mRegisteredElements.contains(el)) {
                listener.onTrackedElementRegistered(el);
            }
        }
    }

    /** Returns whether `listener` is registered; see {@link #addElementTrackerListener}. */
    public boolean hasElementTrackerListener(ElementTrackerListener listener) {
        return mListeners.hasObserver(listener);
    }

    /** Removes `listener` from the list of listeners; see {@link #addElementTrackerListener}. */
    public void removeElementTrackerListener(ElementTrackerListener listener) {
        mListeners.removeObserver(listener);
    }

    // These methods are used internally; called by `TrackedElement`.

    /**
     * Registers `element` with the tracker. This usually happens when: - The element is in a UI
     * hierarchy. - The element has a valid native identifier.
     *
     * <p>An element can only have its events (visibility, activation, custom events) dispatched
     * when it is registered - and in some cases, visible. Visibility of elements is only tracked
     * when they are registered.
     *
     * <p>The element will remain registered until {@link #unregisterElement} is called. Make sure
     * to unregister elements when appropriate to avoid memory leaks.
     */
    void registerElement(TrackedElement element, Activity activity) {
        if (mRegisteredElements.contains(element)) {
            throw new IllegalStateException(
                    String.format(
                            "Element with id %s was added twice.", element.getNativeIdentifier()));
        }

        try (var scope = new ScopedRegisterUnregister(element)) {
            // On the C++ side, `ElementContext` is an opaque handle to the window tree that
            // contains an element. Create a unique window tree ID that will serve as the underlying
            // value of the corresponding `ElementContext` in C++. Currently there is one such value
            // per `Activity`.
            @WindowTreeId Long windowTreeId = mWindowTreeIds.get(activity);
            if (windowTreeId == null) {
                // No id yet for this activity, so increment the counter to create a new value and
                // store it.
                windowTreeId = ++sWindowTreeIdCounter;
                mWindowTreeIds.put(activity, windowTreeId);
            }
            element.setWindowTreeId(windowTreeId);

            // Grab the observer data for the view tree, if this is a `View`.
            ViewTreeObserver observer = null;
            if (element instanceof TrackedElementViews viewsElement) {
                final View view = viewsElement.getView();
                observer = view.getViewTreeObserver();
                var existing = mViewTreeObservers.get(observer);
                if (existing == null) {
                    existing = new HashSet<>();
                    existing.add(element);
                    mViewTreeObservers.put(observer, existing);
                    // TODO: make this so that we only check the specific elements affected by this
                    // tree.
                    observer.addOnGlobalLayoutListener(this);
                } else {
                    existing.add(element);
                }
            }

            // Record the element registry and send events.
            mRegisteredElements.add(element);
            for (ElementTrackerListener listener : mListeners) {
                listener.onTrackedElementRegistered(element);
            }
            maybeUpdateVisibility(element, /* isInTree= */ true);
        }
    }

    /**
     * Unregisters a registered `element`. This is typically done when one of the following happens:
     * - The element is destroyed. - The element is removed from the UI tree. - The element's native
     * identifier is changed or removed (these elements must be unregistered and re-registered).
     *
     * <p>All elements must be unregistered to avoid memory leaks.
     */
    boolean unregisterElement(TrackedElement element) {
        if (!mRegisteredElements.contains(element)) {
            return false;
        }
        try (var scope = new ScopedRegisterUnregister(element)) {
            maybeUpdateVisibility(element, /* isInTree= */ false);
            for (ElementTrackerListener listener : mListeners) {
                listener.onTrackedElementUnregistering(element);
            }

            // Window tree lookup cleanup isn't necessary because the entries in the map will get
            // removed
            // when the corresponding `Activity` is garbage-collected. Not actively removing them
            // also means that if (for whatever reason) all of the elements are removed from an
            // `Activity` but then some are re-added, the previous window ID is preserved.
            element.setWindowTreeId(WindowTreeId.INVALID_ID);

            // Remove the view tree observer. Again, the view may not be associated with the tree
            // anymore, and the number of entries is small, so this should be safe.
            final ViewTreeObserver observer = maybeRemoveEntry(mViewTreeObservers, element);
            if (observer != null && observer.isAlive()) {
                observer.removeOnGlobalLayoutListener(this);
            }

            mRegisteredElements.remove(element);
        }
        return true;
    }

    /**
     * Sends a notification that `element` has been activated. The element should be registered and
     * visible.
     */
    void notifyActivated(TrackedElement element) {
        if (!element.isVisible() || !mRegisteredElements.contains(element)) {
            // Interaction on non-visible element; this can happen in some tests.
            return;
        }
        for (ElementTrackerListener listener : mListeners) {
            listener.onTrackedElementActivated(element);
        }
    }

    /**
     * Notifies a custom event `event` on `element`. The element should be registered and visible.
     */
    void notifyCustomEvent(TrackedElement element, String event) {
        if (!element.isVisible() || !mRegisteredElements.contains(element)) {
            return;
        }
        for (ElementTrackerListener listener : mListeners) {
            listener.onTrackedElementCustomEvent(element, event);
        }
    }

    /**
     * Returns the window tree ID associated with `activity` or {@link WindowTreeId#INVALID_ID} if
     * none.
     */
    public @WindowTreeId long getWindowTreeIdForTesting(Activity activity) {
        final Long id = mWindowTreeIds.get(activity);
        return id != null ? id : WindowTreeId.INVALID_ID;
    }

    /**
     * Forces (or removes forcing of) visibility for elements with the given identifier for testing
     * purposes. Used to ensure that certain basic tests run on all form factors, even if certain
     * buttons would be hidden by default.
     */
    public void setForceElementVisibilityForTesting(String nativeIdentifier, boolean forceVisible) {
        assert mForceVisibility != null;
        if (forceVisible) {
            Integer count = mForceVisibility.get(nativeIdentifier);
            if (count == null) {
                count = 0;
            }
            mForceVisibility.put(nativeIdentifier, count + 1);
        } else {
            Integer count = mForceVisibility.get(nativeIdentifier);
            if (count == null) {
                throw new IllegalStateException(
                        String.format(
                                "Attempted to decrement force-visibility count for %s but count was"
                                        + " already zero.",
                                nativeIdentifier));
            }
            if (count <= 1) {
                mForceVisibility.remove(nativeIdentifier);
            } else {
                mForceVisibility.put(nativeIdentifier, count - 1);
            }
        }
        for (TrackedElement el : new ArrayList<>(mRegisteredElements)) {
            if (nativeIdentifier.equals(el.getNativeIdentifier())
                    && mRegisteredElements.contains(el)) {
                maybeUpdateVisibility(el);
            }
        }
    }

    /**
     * Simulates a click on the element with the given properties. Returns true on success; false on
     * failure.
     */
    public boolean clickElementForTesting(String nativeIdentifier, String secondaryIdentifier) {
        final TrackedElement el = getElement(nativeIdentifier, secondaryIdentifier, true);
        final boolean forceVisible = mForceVisibility.containsKey(nativeIdentifier);
        return el != null && el.clickForTesting(forceVisible); // IN-TEST
    }

    /**
     * Discards the current Tracker instance. Useful when cleaning up after tests to avoid polluting
     * the global singleton with old elements.
     */
    public static void clearInstanceForTesting() {
        sInstance = null;
    }
}
