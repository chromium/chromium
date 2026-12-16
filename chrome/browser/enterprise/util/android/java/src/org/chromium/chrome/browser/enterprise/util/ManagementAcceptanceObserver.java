// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.enterprise.util;

import androidx.annotation.VisibleForTesting;

import org.jni_zero.JNINamespace;
import org.jni_zero.JniType;
import org.jni_zero.JniTypeToken;
import org.jni_zero.JniUniquePtr;
import org.jni_zero.NativeMethods;

import org.chromium.base.Callback;
import org.chromium.base.ThreadUtils;
import org.chromium.base.lifetime.Destroyable;
import org.chromium.build.annotations.NullMarked;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.google_apis.gaia.GaiaId;

import java.util.Objects;

/**
 * Observes changes to account management acceptance for a specific {@link GaiaId} in a {@link
 * Profile}. Only invokes the callback when the acceptance state actually changes.
 *
 * <p>This class must be constructed and destroyed on the UI thread, and callbacks are invoked on
 * the UI thread.
 *
 * <p>Callers must invoke {@link #destroy()} when observation is no longer needed, and should do so
 * before {@code profile} is destroyed (if {@code profile} is destroyed first, observation stops
 * automatically, but {@link #destroy()} is still required to free the native observer).
 */
@JNINamespace("enterprise_util")
@NullMarked
public class ManagementAcceptanceObserver implements Destroyable {
    @VisibleForTesting
    @JniType("::enterprise_util::ManagementAcceptanceObserver")
    public interface NativeManagementAcceptanceObserver extends JniTypeToken {}

    private final JniUniquePtr<NativeManagementAcceptanceObserver> mNativeObserver;

    /**
     * Starts observing account management acceptance changes for {@code gaiaId} in {@code profile}.
     *
     * @param profile The non-OTR {@link Profile} to observe.
     * @param gaiaId The non-empty {@link GaiaId} of the account to observe.
     * @param callback Invoked with the new acceptance state whenever it changes. It is safe for the
     *     callback to call {@link #destroy()}.
     */
    public ManagementAcceptanceObserver(
            Profile profile, GaiaId gaiaId, Callback<Boolean> callback) {
        ThreadUtils.assertOnUiThread();
        Objects.requireNonNull(callback);
        mNativeObserver = ManagementAcceptanceObserverJni.get().init(profile, gaiaId, callback);
    }

    /** Stops observing and destroys the native observer. Safe to call multiple times. */
    @Override
    public void destroy() {
        ThreadUtils.assertOnUiThread();
        mNativeObserver.destroy();
    }

    @VisibleForTesting
    @NativeMethods
    public interface Natives {
        JniUniquePtr<NativeManagementAcceptanceObserver> init(
                @JniType("Profile*") Profile profile,
                @JniType("GaiaId") GaiaId gaiaId,
                @JniType("base::RepeatingCallback<void(bool)>") Callback<Boolean> callback);
    }
}
