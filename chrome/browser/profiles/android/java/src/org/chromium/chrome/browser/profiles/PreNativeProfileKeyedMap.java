// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.profiles;

import static org.chromium.build.NullUtil.assumeNonNull;

import androidx.annotation.CheckResult;

import org.chromium.base.Callback;
import org.chromium.base.Callback2;
import org.chromium.base.ThreadUtils;
import org.chromium.base.lifetime.Destroyable;
import org.chromium.base.lifetime.LifetimeAssert;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.profiles.proto.ProfileTokenProtos.ProfileToken;

import java.util.ArrayList;
import java.util.HashMap;
import java.util.List;
import java.util.Map;

/**
 * A {@link ProfileKeyedMap} that can also provide an object for a regular profile that hasn't been
 * added yet, to callers that only know the {@link ProfileToken} of that profile. For example, on a
 * cold start, Chrome may create several windows for different profiles before native adds those
 * profiles, and each window only has the token from its intent, see {@link ProfileTokenProvider}.
 *
 * <p>Until a regular profile is added, {@link #getForProfileToken} returns a pending instance for
 * the profile's base name (the token's relative path), so windows of different profiles get
 * different instances. A pending instance is moved to its profile when a regular profile with that
 * base name is added, or when that profile or one of its off-the-record profiles is first
 * requested, and is then given the profile through the on-profile-initialized action, if any. A
 * pending instance whose profile is never added is only destroyed when this map is destroyed.
 *
 * <p>The above only applies when AndroidMultiprofile is enabled. When it is disabled, this map
 * keeps the behavior of the singletons that it replaces: {@link #getForProfile} and {@link
 * #getForProfileToken} return a single instance for all profiles. That instance is created by the
 * factory for the Default profile token and a null profile, and is then given its regular profile
 * through the on-profile-initialized action, if any: the original profile of the first call that
 * passes a profile, or the first profile added if the instance was created before that, whichever
 * comes first. That instance is only destroyed when this map is destroyed.
 *
 * <p>All methods must be called on the UI thread.
 *
 * @param <T> The type of the objects in the map.
 */
@NullMarked
public class PreNativeProfileKeyedMap<T> {
    /** Constructs the objects of a {@link PreNativeProfileKeyedMap}. */
    @FunctionalInterface
    public interface Factory<T> {
        /**
         * @param profileToken The token of the regular profile, or of the original profile of an
         *     off-the-record {@code profile}, since persisted state, e.g. with {@link
         *     ProfileSharedPreferences#getForProfileToken}, is per regular profile. Lets a pending
         *     instance read that state before its profile is added.
         * @param profile The profile, or null for a pending instance, or for the single instance
         *     when AndroidMultiprofile is disabled.
         * @return The object.
         */
        T create(ProfileToken profileToken, @Nullable Profile profile);
    }

    private final ProfileKeyedMap<T> mData;
    private final Factory<T> mFactory;
    private final @Nullable Callback<T> mDestroyAction;
    // Pending instances, keyed by the base name of their regular profile.
    private final Map<String, T> mPendingInstances = new HashMap<>();

    // Called on each pending instance when it is moved to its profile. When AndroidMultiprofile is
    // disabled, released once the single instance gets its profile. Released when this map is
    // destroyed.
    private @Nullable Callback2<T, Profile> mOnProfileInitializedAction;
    private @Nullable T mSingleInstance;
    private ProfileManager.@Nullable Observer mProfileManagerObserver;

    /**
     * Creates a map that uses {@link ProfileKeyedMap.ProfileSelection#OWN_INSTANCE}.
     *
     * @param factory Constructs the object for a profile, or a pending instance for a profile
     *     token.
     * @param onProfileInitializedAction The action to be taken on a pending instance when it is
     *     moved to its profile, or on the single instance when AndroidMultiprofile is disabled once
     *     its profile is known, with that regular profile. Lets the instance finish the
     *     profile-dependent initialization that the factory does for a non-null profile.
     * @param destroyAction The action to be taken on an object when its profile is destroyed, or
     *     when this map is destroyed. When AndroidMultiprofile is disabled, the single instance is
     *     only destroyed when this map is destroyed, not when its profile is destroyed. When the
     *     destroy action is set, {@link LifetimeAssert} creation is disabled while the factory and
     *     the on-profile-initialized action run, so they should only construct objects owned and
     *     cleaned up by the entry.
     */
    public PreNativeProfileKeyedMap(
            Factory<T> factory,
            @Nullable Callback2<T, Profile> onProfileInitializedAction,
            @Nullable Callback<T> destroyAction) {
        this(
                ProfileKeyedMap.ProfileSelection.OWN_INSTANCE,
                factory,
                onProfileInitializedAction,
                destroyAction);
    }

    /**
     * @param profileSelection How off-the-record profiles are mapped to objects.
     * @param factory Constructs the object for a profile, or a pending instance for a profile
     *     token.
     * @param onProfileInitializedAction The action to be taken on a pending instance when it is
     *     moved to its profile, or on the single instance when AndroidMultiprofile is disabled once
     *     its profile is known, with that regular profile. Lets the instance finish the
     *     profile-dependent initialization that the factory does for a non-null profile.
     * @param destroyAction The action to be taken on an object when its profile is destroyed, or
     *     when this map is destroyed. When AndroidMultiprofile is disabled, the single instance is
     *     only destroyed when this map is destroyed, not when its profile is destroyed. When the
     *     destroy action is set, {@link LifetimeAssert} creation is disabled while the factory and
     *     the on-profile-initialized action run, so they should only construct objects owned and
     *     cleaned up by the entry.
     */
    public PreNativeProfileKeyedMap(
            @ProfileKeyedMap.ProfileSelection int profileSelection,
            Factory<T> factory,
            @Nullable Callback2<T, Profile> onProfileInitializedAction,
            @Nullable Callback<T> destroyAction) {
        mFactory = factory;
        mOnProfileInitializedAction = onProfileInitializedAction;
        mDestroyAction = destroyAction;
        mData = new ProfileKeyedMap<>(profileSelection, destroyAction);
    }

    /**
     * Gets the object for a profile, creating it with the constructor's factory if needed. Unlike
     * {@link ProfileKeyedMap#getForProfile(Profile)}, this never returns null.
     *
     * @param profile The profile. When AndroidMultiprofile is disabled, the same single instance is
     *     returned for all profiles. If that instance hasn't been given its profile yet, the
     *     original profile of this profile is passed to the on-profile-initialized action.
     * @return The object for the profile.
     */
    public T getForProfile(Profile profile) {
        ThreadUtils.assertOnUiThread();

        // TODO(crbug.com/579838538): Remove `mSingleInstance` and this branch once the
        // AndroidMultiprofile flag is removed.
        if (!ChromeFeatureList.sAndroidMultiprofile.isEnabled()) {
            return getSingleInstance(profile);
        }

        movePendingInstanceToProfileMap(profile.getOriginalProfile());
        // May return different instances for a regular profile and its off-the-record profiles,
        // depending on the ProfileSelection of this map. The factory gets the regular profile's
        // token, see Factory#create().
        return mData.getForProfile(
                profile,
                nonNullProfile ->
                        mFactory.create(
                                ProfileTokenProvider.fromProfile(nonNullProfile), nonNullProfile));
    }

    /**
     * Gets the object for the regular profile of a token, for callers that don't have the {@link
     * Profile}, e.g. because it hasn't been added yet. Returns the same object as {@link
     * #getForProfile} once that profile is added. If the profile has a pending instance, returns it
     * without looking up the profile; it is moved, and given its profile, once this map is notified
     * that the profile was added, or once the profile is requested with {@link #getForProfile}.
     * Otherwise, looks up the profile among the profiles that already have an object, and once
     * native is initialized, with {@link ProfileManager#getLoadedProfiles()}.
     *
     * @param profileToken The token of an existing regular profile, e.g. the window's token from
     *     {@link ProfileTokenProvider}. A pending instance for a profile that is never added, e.g.
     *     because it was deleted, lives until this map is destroyed, and would be given to a new
     *     profile with the same base name.
     * @return The object for the profile, or its pending instance if this map hasn't been notified
     *     that the profile was added. When AndroidMultiprofile is disabled, the single instance;
     *     this call doesn't pass it to the on-profile-initialized action.
     * @throws IllegalArgumentException If the token is for an off-the-record profile, or has no
     *     relative path.
     */
    public T getForProfileToken(ProfileToken profileToken) {
        ThreadUtils.assertOnUiThread();

        if (!profileToken.getOtrProfileId().isEmpty() || profileToken.getRelativePath().isEmpty()) {
            throw new IllegalArgumentException(
                    "PreNativeProfileKeyedMap requires the token of a regular profile, with a"
                            + " relative path and no otr_profile_id.");
        }

        if (!ChromeFeatureList.sAndroidMultiprofile.isEnabled()) {
            return getSingleInstance(/* profile= */ null);
        }

        String baseName = profileToken.getRelativePath();
        // Avoids looking up the profile, since a pending instance is moved once its profile is
        // added or requested.
        T pendingInstance = mPendingInstances.get(baseName);
        if (pendingInstance != null) return pendingInstance;

        Profile regularProfile = findRegularProfile(baseName);
        if (regularProfile != null) return getForProfile(regularProfile);

        try (var ignored = scopedDisableLifetimeAssert()) {
            pendingInstance = mFactory.create(profileToken, /* profile= */ null);
        }
        mPendingInstances.put(baseName, pendingInstance);
        if (mProfileManagerObserver == null) {
            addProfileManagerObserver(this::onProfileAdded);
        }
        return pendingInstance;
    }

    /** Destroys this map, and all the objects in it. */
    public void destroy() {
        ThreadUtils.assertOnUiThread();

        // Stops tracking the instances before the destroy action runs, so that a profile added
        // while it runs doesn't give an instance being destroyed its profile. Like
        // ProfileKeyedMap#destroy(), this also removes the ProfileManager observer first.
        removeProfileManagerObserver();
        mOnProfileInitializedAction = null;
        T singleInstance = mSingleInstance;
        mSingleInstance = null;
        List<T> pendingInstances = new ArrayList<>(mPendingInstances.values());
        mPendingInstances.clear();

        destroyInstance(singleInstance);
        for (T pendingInstance : pendingInstances) {
            destroyInstance(pendingInstance);
        }
        mData.destroy();
    }

    private T getSingleInstance(@Nullable Profile profile) {
        T singleInstance = mSingleInstance;
        if (singleInstance == null) {
            // Without AndroidMultiprofile, Chrome only uses the Default profile, see
            // ActivityProfileProvider.
            try (var ignored = scopedDisableLifetimeAssert()) {
                singleInstance =
                        mFactory.create(
                                ProfileTokenProvider.DEFAULT_PROFILE_TOKEN, /* profile= */ null);
            }
            mSingleInstance = singleInstance;
            if (mOnProfileInitializedAction != null && !ProfileManager.isInitialized()) {
                addProfileManagerObserver(
                        addedProfile ->
                                initializeSingleInstance(addedProfile.getOriginalProfile()));
            }
        }

        // The action is released once the single instance is initialized.
        if (profile != null && mOnProfileInitializedAction != null) {
            initializeSingleInstance(profile.getOriginalProfile());
        }

        return singleInstance;
    }

    /** Gives the single instance its regular profile through the on-profile-initialized action. */
    private void initializeSingleInstance(Profile profile) {
        removeProfileManagerObserver();

        Callback2<T, Profile> onProfileInitializedAction =
                assumeNonNull(mOnProfileInitializedAction);
        // Released so that the single instance is only initialized once.
        mOnProfileInitializedAction = null;
        try (var ignored = scopedDisableLifetimeAssert()) {
            onProfileInitializedAction.onResult(assumeNonNull(mSingleInstance), profile);
        }
    }

    /**
     * Returns the regular profile with the base name if it already has an object in this map, or
     * native has loaded it.
     */
    private @Nullable Profile findRegularProfile(String baseName) {
        // Checks the tracked profiles first, since native may pass a profile to Java, e.g. while
        // initializing its services, before reporting it as added or loaded. This also avoids a JNI
        // call once the profile has an object.
        for (Profile profile : mData.getTrackedProfiles()) {
            if (!profile.isOffTheRecord() && profile.getBaseName().equals(baseName)) return profile;
        }

        if (!ProfileManager.isInitialized()) return null;

        for (Profile profile : ProfileManager.getLoadedProfiles()) {
            if (profile.getBaseName().equals(baseName)) return profile;
        }
        return null;
    }

    private void onProfileAdded(Profile profile) {
        // Defensive: ProfileManager only notifies observers about regular profiles, and an
        // off-the-record profile has the same base name as its original profile.
        if (profile.isOffTheRecord()) return;

        movePendingInstanceToProfileMap(profile);
    }

    /** Moves the pending instance of a regular profile to it, if there is one. */
    private void movePendingInstanceToProfileMap(Profile profile) {
        assert !profile.isOffTheRecord();

        T pendingInstance = mPendingInstances.remove(profile.getBaseName());
        if (pendingInstance == null) return;

        if (mPendingInstances.isEmpty()) removeProfileManagerObserver();

        // Requesting an object for the profile moves the pending instance first.
        assert mData.getForProfile(profile) == null;
        mData.getForProfile(profile, unused -> pendingInstance);
        // Called after the move, so that requesting the object for the profile in the action
        // returns the moved instance.
        if (mOnProfileInitializedAction != null) {
            try (var ignored = scopedDisableLifetimeAssert()) {
                mOnProfileInitializedAction.onResult(pendingInstance, profile);
            }
        }
    }

    /**
     * Observes the {@link ProfileManager} until the pending instances, or the single instance when
     * AndroidMultiprofile is disabled, are given their profiles.
     */
    private void addProfileManagerObserver(Callback<Profile> onProfileAddedCallback) {
        mProfileManagerObserver =
                new ProfileManager.Observer() {
                    @Override
                    public void onProfileAdded(Profile profile) {
                        onProfileAddedCallback.onResult(profile);
                    }

                    @Override
                    public void onProfileDestroyed(Profile profile) {
                        // Pending instances are for profiles that haven't been added, and moved
                        // instances are cleaned up by `mData`.
                    }
                };
        ProfileManager.addObserver(mProfileManagerObserver);
    }

    private void removeProfileManagerObserver() {
        if (mProfileManagerObserver == null) return;

        ProfileManager.removeObserver(mProfileManagerObserver);
        mProfileManagerObserver = null;
    }

    private void destroyInstance(@Nullable T instance) {
        if (instance == null || mDestroyAction == null) return;

        mDestroyAction.onResult(instance);
    }

    /**
     * Like {@link ProfileKeyedMap}, disables {@link LifetimeAssert} while creating or initializing
     * an object that this map destroys, since it lives until its profile or this map is destroyed,
     * which doesn't happen between batched tests.
     */
    @CheckResult
    private LifetimeAssert.@Nullable ScopedDisable scopedDisableLifetimeAssert() {
        return mDestroyAction != null
                ? LifetimeAssert.scopedDisable(
                        "PreNativeProfileKeyedMap entries live until Profile or map destruction,"
                                + " which does not happen between batched tests.")
                : null;
    }

    /** Returns a map that destroys its {@link Destroyable} objects when they are discarded. */
    public static <T extends Destroyable>
            PreNativeProfileKeyedMap<T> createMapOfDestroyablesForTesting(Factory<T> factory) {
        return new PreNativeProfileKeyedMap<>(
                factory, /* onProfileInitializedAction= */ null, Destroyable::destroy);
    }
}
