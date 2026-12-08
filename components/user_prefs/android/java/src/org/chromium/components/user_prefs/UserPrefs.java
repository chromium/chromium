// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.components.user_prefs;

import androidx.annotation.VisibleForTesting;

import org.jni_zero.JNINamespace;
import org.jni_zero.NativeMethods;

import org.chromium.base.ResettersForTesting;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.components.prefs.PrefService;
import org.chromium.content_public.browser.BrowserContextHandle;
import org.chromium.content_public.browser.BrowserStartupController;

import java.util.HashMap;
import java.util.Map;

/**
 * Helper for retrieving a {@link PrefService} from a {@link BrowserContextHandle}. This class is
 * modeled after the C++ class of the same name.
 */
@JNINamespace("user_prefs")
@NullMarked
public class UserPrefs {

    private static @Nullable Map<BrowserContextHandle, PrefService> sPrefServicesForTesting;

    /**
     * Returns the {@link PrefService} associated with the given {@link BrowserContextHandle}.
     *
     * <p>Assumes native is ready (see {@link #areNativePrefsLoaded(BrowserContextHandle)} )}.
     */
    public static PrefService get(BrowserContextHandle browserContextHandle) {
        PrefService prefService = getForTesting(browserContextHandle);
        if (prefService != null) {
            return prefService;
        }
        return UserPrefsJni.get().get(browserContextHandle);
    }

    /** Returns whether we can get and use the PrefService for {@code browserContextHandle}. */
    public static boolean areNativePrefsLoaded(BrowserContextHandle browserContextHandle) {
        if (getForTesting(browserContextHandle) != null) return true;
        if (!BrowserStartupController.getInstance().isNativeStarted()) return false;
        return UserPrefsJni.get().areNativePrefsLoaded(browserContextHandle);
    }

    /**
     * Makes {@link #get} return {@code prefService} for {@code browserContextHandle}. Other handles
     * are unaffected, so a test fails if the code under test uses a profile it didn't expect, such
     * as an off-the-record profile instead of its original profile.
     */
    public static void setPrefServiceForTesting(
            BrowserContextHandle browserContextHandle, PrefService prefService) {
        if (sPrefServicesForTesting == null) {
            sPrefServicesForTesting = new HashMap<>();
            ResettersForTesting.register(() -> sPrefServicesForTesting = null);
        }
        sPrefServicesForTesting.put(browserContextHandle, prefService);
    }

    private static @Nullable PrefService getForTesting(BrowserContextHandle browserContextHandle) {
        return sPrefServicesForTesting == null
                ? null
                : sPrefServicesForTesting.get(browserContextHandle);
    }

    @VisibleForTesting(otherwise = VisibleForTesting.PACKAGE_PRIVATE)
    @NativeMethods
    public interface Natives {
        PrefService get(BrowserContextHandle browserContextHandle);

        boolean areNativePrefsLoaded(BrowserContextHandle browserContextHandle);
    }
}
