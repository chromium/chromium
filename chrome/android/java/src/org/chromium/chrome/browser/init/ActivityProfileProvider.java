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
    private final @Nullable String mProfileBaseName;
    private @Nullable OtrProfileId mOtrProfileId;
    private boolean mHasCreatedOtrProfileId;
    private boolean mDestroyed;

    /**
     * Handles initialization of a ProfileProvider for a given Activity.
     *
     * @param lifecycleDispatcher Provides lifecycle events for the host activity.
     * @param profileToken The encoded token of the profile the Activity was launched for, see
     *     {@link ProfileTokenUtils#getProfileToken(android.content.Intent)}. If null, the last used
     *     regular profile is used. If non-null and unparseable (when {@link
     *     ChromeFeatureList#sAndroidMultiprofile} is enabled), or if it does not resolve to a
     *     profile (e.g. because the profile no longer exists), an {@link IllegalStateException} is
     *     thrown.
     */
    public ActivityProfileProvider(
            ActivityLifecycleDispatcher lifecycleDispatcher, @Nullable String profileToken) {
        mProfileToken = profileToken;
        if (ChromeFeatureList.sAndroidMultiprofile.isEnabled() && mProfileToken != null) {
            mProfileBaseName = ProfileTokenUtils.getOriginalProfileBaseName(mProfileToken);
            if (mProfileBaseName == null) {
                throw new IllegalStateException("The profile token could not be parsed.");
            }
        } else {
            mProfileBaseName = null;
        }
        lifecycleDispatcher.register(this);

        if (ProfileManager.isInitialized()) {
            onProfileManagerReady();
        } else {
            ProfileManager.addObserver(this);
        }
    }

    /**
     * Returns the encoded profile token this Activity was launched with, or null if none was
     * provided. This returns the launch token verbatim without invoking native resolution.
     */
    public @Nullable String getProfileToken() {
        return mProfileToken;
    }

    /**
     * Returns the base name of the regular profile associated with this Activity derived from the
     * launch profile token, or null if no profile token was provided or {@link
     * ChromeFeatureList#sAndroidMultiprofile} is disabled. This value is immutable and never
     * changes after construction.
     */
    public @Nullable String getOriginalProfileBaseName() {
        return mProfileBaseName;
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
        assert !originalProfile.isOffTheRecord();
        if (ChromeFeatureList.sAndroidMultiprofile.isEnabled() && mProfileBaseName != null) {
            String resolvedBaseName = originalProfile.getBaseName();
            if (!mProfileBaseName.equals(resolvedBaseName)) {
                throw new IllegalStateException(
                        "Pre-native profile base name "
                                + mProfileBaseName
                                + " does not match resolved profile "
                                + resolvedBaseName
                                + ".");
            }
        }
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
