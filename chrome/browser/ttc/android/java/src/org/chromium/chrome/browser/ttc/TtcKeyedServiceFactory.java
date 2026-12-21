// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.ttc;

import org.jni_zero.JNINamespace;
import org.jni_zero.JniType;
import org.jni_zero.NativeMethods;

import org.chromium.base.ResettersForTesting;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.profiles.Profile;

import java.util.HashMap;
import java.util.Map;

/** Provides access to the {@link TtcKeyedService} for a profile. */
@JNINamespace("ttc")
@NullMarked
public class TtcKeyedServiceFactory {
    // The services that tests set for single profiles. A null value means the profile has none.
    private static @Nullable Map<Profile, @Nullable TtcKeyedService> sServicesForTesting;

    private TtcKeyedServiceFactory() {}

    /**
     * Returns the service for {@code profile}, or null if TTC is not available for it (e.g. the
     * feature is disabled or the profile is off-the-record). Repeated calls return the same Java
     * object: the native bridge holds it in a global ref for the service's lifetime.
     */
    public static @Nullable TtcKeyedService getForProfile(Profile profile) {
        if (sServicesForTesting != null && sServicesForTesting.containsKey(profile)) {
            return sServicesForTesting.get(profile);
        }
        return TtcKeyedServiceFactoryJni.get().getForProfile(profile);
    }

    /**
     * Makes {@code service} the service of {@code profile}, or makes {@code profile} have none if
     * {@code service} is null. Other profiles are unaffected, so a Robolectric test fails if the
     * code under test asks for the service of a profile it didn't expect.
     */
    public static void setForTesting(Profile profile, @Nullable TtcKeyedService service) {
        if (sServicesForTesting == null) {
            sServicesForTesting = new HashMap<>();
            ResettersForTesting.register(() -> sServicesForTesting = null);
        }
        sServicesForTesting.put(profile, service);
    }

    @NativeMethods
    interface Natives {
        @Nullable TtcKeyedService getForProfile(@JniType("Profile*") Profile profile);
    }
}
