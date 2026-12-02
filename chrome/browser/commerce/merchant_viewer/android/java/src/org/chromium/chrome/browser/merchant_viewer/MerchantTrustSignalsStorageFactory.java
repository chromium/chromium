// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.merchant_viewer;

import androidx.annotation.VisibleForTesting;

import org.chromium.base.supplier.NonNullObservableSupplier;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileKeyedMap;

/** {@link Profile}-aware factory class for MerchantTrustSignalsStorage. */
@NullMarked
class MerchantTrustSignalsStorageFactory {
    @VisibleForTesting
    protected static final ProfileKeyedMap<MerchantTrustSignalsEventStorage> sProfileToStorage =
            ProfileKeyedMap.createMapOfDestroyables();

    private final NonNullObservableSupplier<Profile> mProfileSupplier;

    MerchantTrustSignalsStorageFactory(NonNullObservableSupplier<Profile> profileSupplier) {
        mProfileSupplier = profileSupplier;
    }

    /**
     * @return {@link MerchantTrustSignalsEventStorage} that maps to the latest value of the context
     *     {@link Profile} supplier.
     */
    @Nullable MerchantTrustSignalsEventStorage getForLastUsedProfile() {
        Profile profile = mProfileSupplier.get();
        if (profile == null || profile.isOffTheRecord()) {
            return null;
        }

        return sProfileToStorage.getForProfile(profile, MerchantTrustSignalsEventStorage::new);
    }

    /**
     * Destroys all known {@link MerchantTrustSignalsEventStorage} instances for all value of the
     * context {@link Profile} supplier.
     */
    void destroy() {
        sProfileToStorage.destroy();
    }
}
