// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.fullscreen;

import org.chromium.base.UnownedUserDataHost;
import org.chromium.base.UnownedUserDataKey;
import org.chromium.base.supplier.MonotonicObservableSupplier;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.ui.base.WindowAndroid;

/**
 * Makes the activity's {@link FullscreenManager} available through its {@link WindowAndroid}, so
 * that code outside of chrome_java can observe or exit fullscreen without depending on the
 * activity.
 */
@NullMarked
public final class FullscreenManagerSupplier {
    private static final UnownedUserDataKey<
                    MonotonicObservableSupplier<? extends FullscreenManager>>
            KEY = new UnownedUserDataKey<>();

    /**
     * Returns the {@link FullscreenManager} supplier associated with the given window, or null if
     * the window is null or nothing is attached. Use this to observe when the manager becomes
     * available.
     */
    public static @Nullable MonotonicObservableSupplier<? extends FullscreenManager> from(
            @Nullable WindowAndroid windowAndroid) {
        if (windowAndroid == null) return null;
        return KEY.retrieveDataFromHost(windowAndroid.getUnownedUserDataHost());
    }

    /**
     * Returns the {@link FullscreenManager} associated with the given window, or null if the window
     * is null, nothing is attached, or the manager has not been created yet.
     */
    public static @Nullable FullscreenManager getValueOrNullFrom(
            @Nullable WindowAndroid windowAndroid) {
        MonotonicObservableSupplier<? extends FullscreenManager> supplier = from(windowAndroid);
        return supplier == null ? null : supplier.get();
    }

    /**
     * Attaches a supplier to the given host.
     *
     * @param host The host to attach to.
     * @param supplier The supplier to attach. The same instance must be passed to {@link #destroy}.
     */
    public static void attach(
            UnownedUserDataHost host,
            MonotonicObservableSupplier<? extends FullscreenManager> supplier) {
        KEY.attachToHost(host, supplier);
    }

    /**
     * Detaches the given supplier from any host it is attached to.
     *
     * @param supplier The supplier previously passed to {@link #attach}.
     */
    public static void destroy(MonotonicObservableSupplier<? extends FullscreenManager> supplier) {
        KEY.detachFromAllHosts(supplier);
    }

    private FullscreenManagerSupplier() {}
}
