// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.init;

import org.chromium.base.Log;
import org.chromium.base.supplier.OneshotSupplierImpl;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.lifecycle.ActivityLifecycleDispatcher;
import org.chromium.chrome.browser.lifecycle.DestroyObserver;
import org.chromium.chrome.browser.profiles.OtrProfileId;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileManager;
import org.chromium.chrome.browser.profiles.ProfileProvider;
import org.chromium.chrome.browser.profiles.ProfileTokenUtils;

/**
 * Handles initializing an Activity appropriate ProfileProvider.
 *
 * <p>The provider is bound to the regular profile identified by the Activity's profile token. The
 * token only selects whose profile the Activity belongs to; whether the Activity runs off the
 * record is decided by the Activity itself through {@link #createOffTheRecordProfileId()}. A token
 * for an off-the-record profile, which only resolves while that session is alive, therefore binds
 * the provider to its original profile.
 */
@NullMarked
public class ActivityProfileProvider extends OneshotSupplierImpl<ProfileProvider>
        implements ProfileManager.Observer, DestroyObserver {
    private static final String TAG = "ActivityProfile";

    private final @Nullable String mProfileToken;
    private @Nullable OtrProfileId mOtrProfileId;
    private boolean mHasCreatedOtrProfileId;
    private boolean mDestroyed;

    /**
     * Handles initialization of a ProfileProvider for a given Activity.
     *
     * @param lifecycleDispatcher Provides lifecycle events for the host activity.
     * @param profileToken The encoded token of the profile the Activity was launched for, see
     *     {@link ProfileTokenUtils#getProfileToken(android.content.Intent)}. If null, the last used
     *     regular profile is used. If it does not resolve to a profile, e.g. because the profile no
     *     longer exists, an {@link IllegalStateException} is thrown.
     */
    public ActivityProfileProvider(
            ActivityLifecycleDispatcher lifecycleDispatcher, @Nullable String profileToken) {
        mProfileToken = profileToken;
        lifecycleDispatcher.register(this);

        if (ProfileManager.isInitialized()) {
            onProfileManagerReady();
        } else {
            ProfileManager.addObserver(this);
        }
    }

    @Override
    public void onProfileAdded(Profile profile) {
        assert ProfileManager.isInitialized();
        onProfileManagerReady();
        ProfileManager.removeObserver(this);
    }

    @Override
    public void onProfileDestroyed(Profile profile) {}

    private void onProfileManagerReady() {
        if (mProfileToken == null) {
            // TODO(crbug.com/40254448): Remove the getLastUsedRegularProfile() fallback once all
            // Activity launch paths pass an explicit profile token.
            if (ChromeFeatureList.sAndroidMultiprofile.isEnabled()) {
                Log.e(TAG, "ProfileToken is null; falling back to getLastUsedRegularProfile().");
            }
            setProfileProvider(ProfileManager.getLastUsedRegularProfile());
            return;
        }
        ProfileTokenUtils.resolveProfileToken(
                mProfileToken,
                (profile) -> {
                    if (mDestroyed) return;
                    // Browser initialization waits for the provider, so it can't stay unset.
                    if (profile == null) {
                        throw new IllegalStateException(
                                "The profile token did not resolve to a profile.");
                    }
                    // Normalize to the owning regular profile in case the token identifies an
                    // off-the-record profile.
                    setProfileProvider(profile.getOriginalProfile());
                });
    }

    private void setProfileProvider(Profile originalProfile) {
        set(
                new ProfileProvider() {
                    @Override
                    public Profile getOriginalProfile() {
                        return originalProfile;
                    }

                    @Override
                    public @Nullable Profile getOffTheRecordProfile(boolean createIfNeeded) {
                        Profile originalProfile = getOriginalProfile();
                        OtrProfileId otrProfileId = getOrCreateOtrProfileId();
                        return otrProfileId == null
                                ? originalProfile.getPrimaryOtrProfile(createIfNeeded)
                                : originalProfile.getOffTheRecordProfile(
                                        otrProfileId, createIfNeeded);
                    }
                });
    }

    private @Nullable OtrProfileId getOrCreateOtrProfileId() {
        if (!mHasCreatedOtrProfileId) {
            mOtrProfileId = createOffTheRecordProfileId();
            mHasCreatedOtrProfileId = true;
        }
        return mOtrProfileId;
    }

    /**
     * Create the OtrProfileId that should be used for the incognito profile of this provider. If
     * null, the default OffTheRecord profile will be used.
     */
    protected @Nullable OtrProfileId createOffTheRecordProfileId() {
        return null;
    }

    @Override
    public void onDestroy() {
        mDestroyed = true;
        ProfileManager.removeObserver(this);
    }
}
