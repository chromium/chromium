// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tabmodel.undo;

import org.chromium.base.ObserverList;
import org.chromium.base.ThreadUtils;
import org.chromium.base.UserData;
import org.chromium.base.UserDataHost;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.tabmodel.TabModel;

/**
 * Per-{@link TabModel} host for undo-bar callbacks invoked with an {@link UndoClosureSnapshot} when
 * undoable tab closures complete.
 *
 * <p>Attached lazily to {@link TabModel#getUserDataHost()} on first registration and cleaned up
 * automatically when the owning {@link TabModel} is destroyed. All methods must be called on the UI
 * thread.
 */
@NullMarked
public final class UndoBarCallbackHost implements UserData {
    /**
     * Callback invoked with an {@link UndoClosureSnapshot} when an undoable tab closure completes.
     */
    @FunctionalInterface
    public interface UndoBarCallback {
        /**
         * Handles an undoable tab closure snapshot.
         *
         * @param snapshot The snapshot of the undoable closure.
         * @return {@code true} to accept responsibility for {@code snapshot} and its deferred
         *     cleanup callback (the accepting callback must invoke {@link
         *     UndoClosureSnapshot#cleanup()} on terminal drop/dismiss without restoring; when
         *     multiple controllers share a profile-scoped {@code TabModel}, coordinate via {@link
         *     UndoClosureSnapshot#claim()} and {@link UndoClosureSnapshot#isClaimed()} so unclaimed
         *     references do not run cleanup prematurely); {@code false} to decline ownership, in
         *     which case the callback must not invoke {@link UndoClosureSnapshot#cleanup()}.
         */
        boolean onUndoableClosure(UndoClosureSnapshot snapshot);
    }

    private static final Class<UndoBarCallbackHost> USER_DATA_KEY = UndoBarCallbackHost.class;

    private final ObserverList<UndoBarCallback> mCallbacks = new ObserverList<>();
    private @Nullable UndoClosureSnapshot mPendingSnapshot;

    private UndoBarCallbackHost() {}

    /**
     * Registers a callback to be notified with an {@link UndoClosureSnapshot} when tabs are closed
     * with undo support on {@code tabModel}. No-ops if {@code tabModel} does not provide a {@link
     * UserDataHost}.
     */
    public static void addCallback(TabModel tabModel, UndoBarCallback callback) {
        ThreadUtils.assertOnUiThread();
        UserDataHost userDataHost = tabModel.getUserDataHost();
        if (userDataHost == null) return;
        UndoBarCallbackHost host = userDataHost.getUserData(USER_DATA_KEY);
        if (host == null) {
            host = userDataHost.setUserData(USER_DATA_KEY, new UndoBarCallbackHost());
        }
        host.mCallbacks.addObserver(callback);
    }

    /**
     * Unregisters a previously registered undo-bar callback from {@code tabModel}. No-ops if {@code
     * tabModel} has no attached host.
     */
    public static void removeCallback(TabModel tabModel, UndoBarCallback callback) {
        ThreadUtils.assertOnUiThread();
        UndoBarCallbackHost host = from(tabModel);
        if (host != null) {
            host.mCallbacks.removeObserver(callback);
        }
    }

    /** Returns whether {@code tabModel} currently has any registered undo-bar callbacks. */
    public static boolean hasCallbacks(TabModel tabModel) {
        ThreadUtils.assertOnUiThread();
        UndoBarCallbackHost host = from(tabModel);
        return host != null && !host.mCallbacks.isEmpty();
    }

    /**
     * Stores {@code snapshot} as the pending undo-bar closure on {@code tabModel} until {@link
     * #dispatchPendingClosure} is called. No-ops if {@code tabModel} has no attached host.
     */
    public static void setPendingClosure(TabModel tabModel, UndoClosureSnapshot snapshot) {
        ThreadUtils.assertOnUiThread();
        UndoBarCallbackHost host = from(tabModel);
        if (host != null) {
            assert host.mPendingSnapshot == null;
            host.mPendingSnapshot = snapshot;
        }
    }

    /**
     * Dispatches and clears any pending {@link UndoClosureSnapshot} stored on {@code tabModel} to
     * all registered undo-bar callbacks, attaching {@code cleanupRunnable} for deferred disposal if
     * any callback accepts ownership. If no callback accepts ownership, disarms {@code
     * cleanupRunnable} without running it and returns {@code false}.
     *
     * @param tabModel The model whose pending closure should be dispatched.
     * @param cleanupRunnable Deferred cleanup runnable to attach to the snapshot while owned by an
     *     accepting callback.
     * @return Whether any registered callback accepted ownership of the pending snapshot.
     */
    public static boolean dispatchPendingClosure(TabModel tabModel, Runnable cleanupRunnable) {
        ThreadUtils.assertOnUiThread();
        UndoBarCallbackHost host = from(tabModel);
        if (host == null) return false;
        UndoClosureSnapshot snapshot = host.mPendingSnapshot;
        host.mPendingSnapshot = null;
        if (snapshot == null || host.mCallbacks.isEmpty()) return false;

        snapshot.setCleanupRunnable(cleanupRunnable);
        boolean accepted = false;
        for (UndoBarCallback callback : host.mCallbacks) {
            if (callback.onUndoableClosure(snapshot)) {
                accepted = true;
            }
        }
        if (!accepted) {
            snapshot.cancelCleanup();
        }
        return accepted;
    }

    private static @Nullable UndoBarCallbackHost from(TabModel tabModel) {
        UserDataHost userDataHost = tabModel.getUserDataHost();
        if (userDataHost == null) return null;
        return userDataHost.getUserData(USER_DATA_KEY);
    }

    @Override
    public void destroy() {
        mCallbacks.clear();
        mPendingSnapshot = null;
    }
}
