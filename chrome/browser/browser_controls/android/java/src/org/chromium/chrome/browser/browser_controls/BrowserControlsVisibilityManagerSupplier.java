// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.browser_controls;

import org.chromium.base.UnownedUserDataHost;
import org.chromium.base.UnownedUserDataKey;
import org.chromium.base.supplier.MonotonicObservableSupplier;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.ui.base.WindowAndroid;

/**
 * Makes the activity's {@link BrowserControlsVisibilityManager} available through its {@link
 * WindowAndroid}, so that code outside of chrome_java can control browser controls visibility
 * without depending on the activity.
 */
@NullMarked
public final class BrowserControlsVisibilityManagerSupplier {
    private static final UnownedUserDataKey<
                    MonotonicObservableSupplier<? extends BrowserControlsVisibilityManager>>
            KEY = new UnownedUserDataKey<>();

    /**
     * Returns the {@link BrowserControlsVisibilityManager} supplier associated with the given
     * window, or null if the window is null or nothing is attached. Use this to observe when the
     * manager becomes available.
     */
    public static @Nullable MonotonicObservableSupplier<? extends BrowserControlsVisibilityManager>
            from(@Nullable WindowAndroid windowAndroid) {
        if (windowAndroid == null) return null;
        return KEY.retrieveDataFromHost(windowAndroid.getUnownedUserDataHost());
    }

    /**
     * Returns the {@link BrowserControlsVisibilityManager} associated with the given window, or
     * null if the window is null, nothing is attached, or the manager has not been created yet.
     */
    public static @Nullable BrowserControlsVisibilityManager getValueOrNullFrom(
            @Nullable WindowAndroid windowAndroid) {
        MonotonicObservableSupplier<? extends BrowserControlsVisibilityManager> supplier =
                from(windowAndroid);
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
            MonotonicObservableSupplier<? extends BrowserControlsVisibilityManager> supplier) {
        KEY.attachToHost(host, supplier);
    }

    /**
     * Detaches the given supplier from any host it is attached to.
     *
     * @param supplier The supplier previously passed to {@link #attach}.
     */
    public static void destroy(
            MonotonicObservableSupplier<? extends BrowserControlsVisibilityManager> supplier) {
        KEY.detachFromAllHosts(supplier);
    }

    private BrowserControlsVisibilityManagerSupplier() {}
}
