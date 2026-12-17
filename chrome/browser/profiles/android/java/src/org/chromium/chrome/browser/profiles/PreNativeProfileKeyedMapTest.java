// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.profiles;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNotSame;
import static org.junit.Assert.assertSame;
import static org.junit.Assert.assertThrows;
import static org.junit.Assert.assertTrue;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.verifyNoInteractions;
import static org.mockito.Mockito.when;

import org.junit.After;
import org.junit.Assume;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;

import org.chromium.base.Callback;
import org.chromium.base.lifetime.Destroyable;
import org.chromium.base.lifetime.LifetimeAssert;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.build.BuildConfig;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.profiles.proto.ProfileTokenProtos.ProfileToken;

import java.util.ArrayList;
import java.util.Arrays;
import java.util.List;

/** Unit tests for {@link PreNativeProfileKeyedMap}. */
@RunWith(BaseRobolectricTestRunner.class)
@EnableFeatures(ChromeFeatureList.ANDROID_MULTIPROFILE)
public class PreNativeProfileKeyedMapTest {
    private static final String DEFAULT_PROFILE = ProfileManager.DEFAULT_PROFILE_BASE_NAME;
    private static final String OTHER_PROFILE = "Profile 1";
    private static final ProfileToken DEFAULT_TOKEN = ProfileTokenProvider.DEFAULT_PROFILE_TOKEN;
    private static final ProfileToken OTHER_TOKEN =
            ProfileToken.newBuilder().setRelativePath(OTHER_PROFILE).build();

    @Rule public final MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private Profile mProfile;
    @Mock private Profile mIncognitoProfile;
    @Mock private Profile mOtherProfile;
    @Mock private Destroyable mDestroyable;
    @Mock private ProfileManager.Natives mProfileManagerNatives;

    // Returned by ProfileManager#getLoadedProfiles(), see addProfile().
    private final List<Profile> mLoadedProfiles = new ArrayList<>();
    private final List<Object> mDestroyedObjects = new ArrayList<>();
    private final List<ProfileToken> mFactoryTokens = new ArrayList<>();
    private final List<@Nullable Profile> mFactoryProfiles = new ArrayList<>();
    // The profiles passed to the on-profile-initialized action, in call order.
    private final List<Profile> mProfileInitializedProfiles = new ArrayList<>();

    private PreNativeProfileKeyedMap<Object> mMap;

    @Before
    public void setUp() {
        ProfileManager.resetForTesting();
        ProfileManagerJni.setInstanceForTesting(mProfileManagerNatives);
        when(mProfileManagerNatives.getLoadedProfiles()).thenReturn(mLoadedProfiles);
        when(mProfile.getBaseName()).thenReturn(DEFAULT_PROFILE);
        when(mProfile.getOriginalProfile()).thenReturn(mProfile);
        when(mIncognitoProfile.getBaseName()).thenReturn(DEFAULT_PROFILE);
        when(mIncognitoProfile.isOffTheRecord()).thenReturn(true);
        when(mIncognitoProfile.getOriginalProfile()).thenReturn(mProfile);
        when(mOtherProfile.getBaseName()).thenReturn(OTHER_PROFILE);
        when(mOtherProfile.getOriginalProfile()).thenReturn(mOtherProfile);
        mMap =
                new PreNativeProfileKeyedMap<>(
                        this::createObject, this::recordProfileInitialized, mDestroyedObjects::add);
    }

    @After
    public void tearDown() {
        mMap.destroy();
        ProfileManager.resetForTesting();
    }

    @Test
    public void testPendingInstancesAreSeparatePerProfileToken() {
        Object defaultInstance = mMap.getForProfileToken(DEFAULT_TOKEN);
        Object otherInstance = mMap.getForProfileToken(OTHER_TOKEN);

        assertNotSame(defaultInstance, otherInstance);
        assertSame(defaultInstance, mMap.getForProfileToken(DEFAULT_TOKEN));
        assertSame(otherInstance, mMap.getForProfileToken(OTHER_TOKEN));
        assertEquals(List.of(DEFAULT_TOKEN, OTHER_TOKEN), mFactoryTokens);
        assertEquals(Arrays.asList(null, null), mFactoryProfiles);
    }

    @Test
    public void testPendingInstancesAreMovedToTheirProfilesWhenAdded() {
        Object defaultInstance = mMap.getForProfileToken(DEFAULT_TOKEN);
        Object otherInstance = mMap.getForProfileToken(OTHER_TOKEN);

        addProfile(mProfile);
        assertEquals(List.of(mProfile), mProfileInitializedProfiles);
        addProfile(mOtherProfile);

        assertEquals(List.of(mProfile, mOtherProfile), mProfileInitializedProfiles);
        assertSame(defaultInstance, mMap.getForProfile(mProfile));
        assertSame(otherInstance, mMap.getForProfile(mOtherProfile));
        assertTrue(mDestroyedObjects.isEmpty());
    }

    @Test
    public void testPendingInstanceForProfileAddedAfterFirstProfile() {
        mMap.getForProfileToken(DEFAULT_TOKEN);
        // Moving the only pending instance stops observing the ProfileManager.
        addProfile(mProfile);
        Object otherInstance = mMap.getForProfileToken(OTHER_TOKEN);
        // The other profile isn't loaded yet, so it also gets a pending instance, which the
        // factory creates without a profile.
        assertEquals(Arrays.asList(null, null), mFactoryProfiles);

        addProfile(mOtherProfile);

        assertEquals(List.of(mProfile, mOtherProfile), mProfileInitializedProfiles);
        assertSame(otherInstance, mMap.getForProfile(mOtherProfile));
    }

    @Test
    public void testPendingInstanceIgnoresOffTheRecordProfile() {
        Object pendingInstance = mMap.getForProfileToken(DEFAULT_TOKEN);

        ProfileManager.onProfileAdded(mIncognitoProfile);
        assertTrue(mProfileInitializedProfiles.isEmpty());
        addProfile(mProfile);

        assertEquals(List.of(mProfile), mProfileInitializedProfiles);
        assertSame(pendingInstance, mMap.getForProfile(mProfile));
    }

    @Test
    public void testGetForProfileTokenReturnsObjectOfLoadedProfile() {
        addProfile(mProfile);
        Object object = mMap.getForProfile(mProfile);

        assertSame(object, mMap.getForProfileToken(DEFAULT_TOKEN));
        assertEquals(List.of(DEFAULT_TOKEN), mFactoryTokens);
        assertEquals(List.of(mProfile), mFactoryProfiles);
        assertTrue(mProfileInitializedProfiles.isEmpty());
    }

    @Test
    public void testGetForProfileTokenSkipsTrackedOffTheRecordProfile() {
        addProfile(mProfile);
        // Only the off-the-record profile has an object, since the map uses OWN_INSTANCE.
        Object incognitoObject = mMap.getForProfile(mIncognitoProfile);

        Object object = mMap.getForProfileToken(DEFAULT_TOKEN);

        assertNotSame(incognitoObject, object);
        assertSame(object, mMap.getForProfile(mProfile));
        // Both objects are created for their profiles, with the token of the regular profile.
        assertEquals(List.of(mIncognitoProfile, mProfile), mFactoryProfiles);
        assertEquals(List.of(DEFAULT_TOKEN, DEFAULT_TOKEN), mFactoryTokens);
    }

    @Test
    public void testGetForProfileTokenReturnsObjectOfProfileNotLoadedYet() {
        // A profile may be requested before native reports it as loaded.
        Object object = mMap.getForProfile(mProfile);

        assertSame(object, mMap.getForProfileToken(DEFAULT_TOKEN));
        addProfile(mProfile);

        assertSame(object, mMap.getForProfile(mProfile));
        assertEquals(List.of(mProfile), mFactoryProfiles);
        assertTrue(mProfileInitializedProfiles.isEmpty());
    }

    @Test
    public void testPendingInstanceMovesWhenEarlierObserverRequestsProfile() {
        testEarlierObserverRequestImpl(
                /* requestWithToken= */ false, /* expectMovedOnRequest= */ true);
    }

    @Test
    public void testPendingInstanceIsNotMovedWhenEarlierObserverRequestsProfileToken() {
        testEarlierObserverRequestImpl(
                /* requestWithToken= */ true, /* expectMovedOnRequest= */ false);
    }

    @Test
    public void testPendingInstanceIsReturnedWithoutLookingUpLoadedProfiles() {
        // Initializes the ProfileManager, so that the loaded profiles are looked up.
        addProfile(mProfile);
        Object otherInstance = mMap.getForProfileToken(OTHER_TOKEN);

        assertSame(otherInstance, mMap.getForProfileToken(OTHER_TOKEN));

        // Only looked up when the pending instance was created.
        verify(mProfileManagerNatives, times(1)).getLoadedProfiles();
    }

    @Test
    public void testPendingInstanceIsSharedWithRequestedOffTheRecordProfile() {
        testOffTheRecordProfileRequestImpl(
                ProfileKeyedMap.ProfileSelection.REDIRECTED_TO_ORIGINAL, /* expectShared= */ true);
    }

    @Test
    public void testPendingInstanceMovesWhenOffTheRecordProfileIsRequested() {
        testOffTheRecordProfileRequestImpl(
                ProfileKeyedMap.ProfileSelection.OWN_INSTANCE, /* expectShared= */ false);
    }

    @Test
    public void testMovedPendingInstanceIsSharedWithOffTheRecordProfile() {
        recreateMap(ProfileKeyedMap.ProfileSelection.REDIRECTED_TO_ORIGINAL);
        Object pendingInstance = mMap.getForProfileToken(DEFAULT_TOKEN);

        addProfile(mProfile);

        assertSame(pendingInstance, mMap.getForProfile(mIncognitoProfile));
        assertTrue(mDestroyedObjects.isEmpty());
    }

    @Test
    public void testObjectIsCreatedLazilyWithoutPendingInstance() {
        addProfile(mProfile);
        assertTrue(mFactoryProfiles.isEmpty());

        Object object = mMap.getForProfile(mProfile);

        assertSame(object, mMap.getForProfile(mProfile));
        assertEquals(List.of(mProfile), mFactoryProfiles);
        assertTrue(mProfileInitializedProfiles.isEmpty());
    }

    @Test
    public void testMovedPendingInstanceIsDestroyedWithProfile() {
        Object pendingInstance = mMap.getForProfileToken(DEFAULT_TOKEN);
        addProfile(mProfile);
        assertTrue(mDestroyedObjects.isEmpty());

        ProfileManager.onProfileDestroyed(mProfile);

        assertEquals(List.of(pendingInstance), mDestroyedObjects);
    }

    @Test
    public void testOnProfileInitializedActionGetsMovedInstance() {
        List<Object> profileInitializedObjects = new ArrayList<>();
        List<Object> requestedObjects = new ArrayList<>();
        mMap.destroy();
        mMap =
                new PreNativeProfileKeyedMap<>(
                        this::createObject,
                        (object, profile) -> {
                            profileInitializedObjects.add(object);
                            requestedObjects.add(mMap.getForProfile(profile));
                        },
                        mDestroyedObjects::add);
        Object pendingInstance = mMap.getForProfileToken(DEFAULT_TOKEN);

        addProfile(mProfile);

        assertEquals(List.of(pendingInstance), profileInitializedObjects);
        // The pending instance is already in the map when the action is called.
        assertEquals(List.of(pendingInstance), requestedObjects);
    }

    @Test
    public void testPendingInstanceOfProfileNeverAddedIsOnlyDestroyedWithMap() {
        Object otherInstance = mMap.getForProfileToken(OTHER_TOKEN);

        addProfile(mProfile);
        assertTrue(mDestroyedObjects.isEmpty());
        assertTrue(mProfileInitializedProfiles.isEmpty());
        Object profileObject = mMap.getForProfile(mProfile);
        assertNotSame(otherInstance, profileObject);

        mMap.destroy();

        // Pending instances are destroyed before the profile objects.
        assertEquals(List.of(otherInstance, profileObject), mDestroyedObjects);
    }

    @Test
    public void testMapStopsObservingOnceNoInstanceIsPending() {
        Object pendingInstance = mMap.getForProfileToken(DEFAULT_TOKEN);
        addProfile(mProfile);

        addProfile(mOtherProfile);

        assertTrue(mDestroyedObjects.isEmpty());
        assertSame(pendingInstance, mMap.getForProfile(mProfile));
        // The map stopped observing the ProfileManager.
        verifyNoInteractions(mOtherProfile);
    }

    @Test
    public void testDestroyDestroysPendingInstancesAndProfileObjects() {
        Profile thirdProfile = mock(Profile.class);
        when(thirdProfile.getBaseName()).thenReturn("Profile 2");
        when(thirdProfile.getOriginalProfile()).thenReturn(thirdProfile);
        Object defaultInstance = mMap.getForProfileToken(DEFAULT_TOKEN);
        Object otherInstance = mMap.getForProfileToken(OTHER_TOKEN);
        Object thirdObject = mMap.getForProfile(thirdProfile);
        assertTrue(mProfileInitializedProfiles.isEmpty());

        mMap.destroy();
        addProfile(mProfile);

        assertEquals(3, mDestroyedObjects.size());
        assertTrue(mDestroyedObjects.contains(defaultInstance));
        assertTrue(mDestroyedObjects.contains(otherInstance));
        assertTrue(mDestroyedObjects.contains(thirdObject));
        // The map stopped observing the ProfileManager.
        verifyNoInteractions(mProfile);
    }

    @Test
    public void testPendingInstanceIsNotInitializedByProfileAddedDuringDestroy() {
        testNotInitializedByProfileAddedDuringDestroyImpl();
    }

    @Test
    public void testMapOfDestroyables() {
        PreNativeProfileKeyedMap<Destroyable> map =
                PreNativeProfileKeyedMap.createMapOfDestroyablesForTesting(
                        (profileToken, profile) -> mDestroyable);
        map.getForProfileToken(DEFAULT_TOKEN);

        map.destroy();

        verify(mDestroyable).destroy();
    }

    @Test
    public void testOffTheRecordProfileTokenIsRejected() {
        ProfileToken incognitoToken =
                DEFAULT_TOKEN.toBuilder().setOtrProfileId("Incognito").build();

        assertThrows(IllegalArgumentException.class, () -> mMap.getForProfileToken(incognitoToken));
    }

    @Test
    public void testProfileTokenWithoutRelativePathIsRejected() {
        assertThrows(
                IllegalArgumentException.class,
                () -> mMap.getForProfileToken(ProfileToken.getDefaultInstance()));
    }

    @Test
    @DisableFeatures(ChromeFeatureList.ANDROID_MULTIPROFILE)
    public void testSingleInstanceForAllProfilesWithoutMultiprofile() {
        Object singleInstance = mMap.getForProfileToken(OTHER_TOKEN);

        addProfile(mProfile);
        addProfile(mOtherProfile);

        assertSame(singleInstance, mMap.getForProfileToken(DEFAULT_TOKEN));
        assertSame(singleInstance, mMap.getForProfile(mProfile));
        assertSame(singleInstance, mMap.getForProfile(mIncognitoProfile));
        assertSame(singleInstance, mMap.getForProfile(mOtherProfile));
        assertEquals(List.of(DEFAULT_TOKEN), mFactoryTokens);
        assertEquals(Arrays.asList((Profile) null), mFactoryProfiles);
        assertTrue(mDestroyedObjects.isEmpty());
        // Only initialized for the first profile added.
        assertEquals(List.of(mProfile), mProfileInitializedProfiles);
    }

    @Test
    @DisableFeatures(ChromeFeatureList.ANDROID_MULTIPROFILE)
    public void testSingleInstanceIsInitializedForFirstRequestedProfileWithoutMultiprofile() {
        Object singleInstance = mMap.getForProfile(mIncognitoProfile);

        mMap.getForProfile(mOtherProfile);
        addProfile(mOtherProfile);

        assertSame(singleInstance, mMap.getForProfileToken(OTHER_TOKEN));
        // Initialized once, with the original profile of the first requested profile.
        assertEquals(List.of(mProfile), mProfileInitializedProfiles);
    }

    @Test
    @DisableFeatures(ChromeFeatureList.ANDROID_MULTIPROFILE)
    public void testSingleInstanceCreatedAfterFirstProfileWaitsForProfileWithoutMultiprofile() {
        addProfile(mProfile);
        Object singleInstance = mMap.getForProfileToken(DEFAULT_TOKEN);
        assertTrue(mProfileInitializedProfiles.isEmpty());

        assertSame(singleInstance, mMap.getForProfile(mProfile));

        assertEquals(List.of(mProfile), mProfileInitializedProfiles);
    }

    @Test
    @DisableFeatures(ChromeFeatureList.ANDROID_MULTIPROFILE)
    public void testDestroyBeforeSingleInstanceIsInitializedWithoutMultiprofile() {
        Object singleInstance = mMap.getForProfileToken(DEFAULT_TOKEN);

        mMap.destroy();
        addProfile(mProfile);

        assertEquals(List.of(singleInstance), mDestroyedObjects);
        assertTrue(mProfileInitializedProfiles.isEmpty());
        // The map stopped observing the ProfileManager.
        verifyNoInteractions(mProfile);
    }

    @Test
    @DisableFeatures(ChromeFeatureList.ANDROID_MULTIPROFILE)
    public void testSingleInstanceIsNotInitializedByProfileAddedDuringDestroyWithoutMultiprofile() {
        testNotInitializedByProfileAddedDuringDestroyImpl();
    }

    @Test
    @DisableFeatures(ChromeFeatureList.ANDROID_MULTIPROFILE)
    public void testSingleInstanceIsOnlyDestroyedWithMapWithoutMultiprofile() {
        addProfile(mProfile);
        Object singleInstance = mMap.getForProfile(mProfile);

        ProfileManager.onProfileDestroyed(mProfile);

        assertTrue(mDestroyedObjects.isEmpty());
        assertSame(singleInstance, mMap.getForProfileToken(DEFAULT_TOKEN));
        assertEquals(Arrays.asList((Profile) null), mFactoryProfiles);

        mMap.destroy();

        assertEquals(List.of(singleInstance), mDestroyedObjects);
        assertEquals(List.of(mProfile), mProfileInitializedProfiles);
    }

    @Test
    public void testLifetimeAssertIsDisabledWithDestroyAction() {
        Assume.assumeTrue(BuildConfig.ENABLE_ASSERTS);

        List<@Nullable LifetimeAssert> lifetimeAsserts =
                createLifetimeAssertsInFactoryAndAction(mDestroyedObjects::add);

        // Created for the pending instance, and when it is moved to its profile.
        assertEquals(Arrays.asList(null, null), lifetimeAsserts);
    }

    @Test
    public void testLifetimeAssertIsEnabledWithoutDestroyAction() {
        Assume.assumeTrue(BuildConfig.ENABLE_ASSERTS);

        List<@Nullable LifetimeAssert> lifetimeAsserts =
                createLifetimeAssertsInFactoryAndAction(/* destroyAction= */ null);

        assertEquals(2, lifetimeAsserts.size());
        for (LifetimeAssert lifetimeAssert : lifetimeAsserts) {
            assertNotNull(lifetimeAssert);
            LifetimeAssert.destroy(lifetimeAssert);
        }
    }

    @Test
    @DisableFeatures(ChromeFeatureList.ANDROID_MULTIPROFILE)
    public void testLifetimeAssertIsDisabledForSingleInstanceWithDestroyAction() {
        Assume.assumeTrue(BuildConfig.ENABLE_ASSERTS);

        List<@Nullable LifetimeAssert> lifetimeAsserts =
                createLifetimeAssertsInFactoryAndAction(mDestroyedObjects::add);

        // Created for the single instance, and when it is initialized for its profile.
        assertEquals(Arrays.asList(null, null), lifetimeAsserts);
    }

    private void testOffTheRecordProfileRequestImpl(
            @ProfileKeyedMap.ProfileSelection int profileSelection, boolean expectShared) {
        recreateMap(profileSelection);
        Object pendingInstance = mMap.getForProfileToken(DEFAULT_TOKEN);

        Object incognitoObject = mMap.getForProfile(mIncognitoProfile);
        addProfile(mProfile);

        if (expectShared) {
            assertSame(pendingInstance, incognitoObject);
            assertEquals(List.of(DEFAULT_TOKEN), mFactoryTokens);
        } else {
            assertNotSame(pendingInstance, incognitoObject);
            // The off-the-record profile's object gets the token of its original profile.
            assertEquals(List.of(DEFAULT_TOKEN, DEFAULT_TOKEN), mFactoryTokens);
        }
        assertSame(pendingInstance, mMap.getForProfile(mProfile));
        assertTrue(mDestroyedObjects.isEmpty());
        // The pending instance is moved to the original profile in both cases.
        assertEquals(List.of(mProfile), mProfileInitializedProfiles);
    }

    private void testEarlierObserverRequestImpl(
            boolean requestWithToken, boolean expectMovedOnRequest) {
        List<Object> requestedObjects = new ArrayList<>();
        List<Integer> initializedCountsOnRequest = new ArrayList<>();
        ProfileManager.addObserver(
                new ProfileManager.Observer() {
                    @Override
                    public void onProfileAdded(Profile profile) {
                        requestedObjects.add(
                                requestWithToken
                                        ? mMap.getForProfileToken(DEFAULT_TOKEN)
                                        : mMap.getForProfile(profile));
                        initializedCountsOnRequest.add(mProfileInitializedProfiles.size());
                    }

                    @Override
                    public void onProfileDestroyed(Profile profile) {}
                });
        Object pendingInstance = mMap.getForProfileToken(DEFAULT_TOKEN);

        addProfile(mProfile);

        assertEquals(List.of(pendingInstance), requestedObjects);
        assertEquals(List.of(expectMovedOnRequest ? 1 : 0), initializedCountsOnRequest);
        // Moved by the end of the notification in both cases.
        assertEquals(List.of(mProfile), mProfileInitializedProfiles);
        assertSame(pendingInstance, mMap.getForProfile(mProfile));
    }

    private void testNotInitializedByProfileAddedDuringDestroyImpl() {
        mMap.destroy();
        mMap =
                new PreNativeProfileKeyedMap<>(
                        this::createObject,
                        this::recordProfileInitialized,
                        object -> {
                            mDestroyedObjects.add(object);
                            addProfile(mProfile);
                        });
        Object instance = mMap.getForProfileToken(DEFAULT_TOKEN);

        mMap.destroy();

        assertEquals(List.of(instance), mDestroyedObjects);
        assertTrue(mProfileInitializedProfiles.isEmpty());
    }

    private void recreateMap(@ProfileKeyedMap.ProfileSelection int profileSelection) {
        mMap.destroy();
        mMap =
                new PreNativeProfileKeyedMap<>(
                        profileSelection,
                        this::createObject,
                        this::recordProfileInitialized,
                        mDestroyedObjects::add);
    }

    private void recordProfileInitialized(Object object, Profile profile) {
        mProfileInitializedProfiles.add(profile);
    }

    private List<@Nullable LifetimeAssert> createLifetimeAssertsInFactoryAndAction(
            @Nullable Callback<Object> destroyAction) {
        // A LifetimeAssert is null when it's created while LifetimeAssert is disabled.
        List<@Nullable LifetimeAssert> lifetimeAsserts = new ArrayList<>();
        mMap.destroy();
        mMap =
                new PreNativeProfileKeyedMap<>(
                        (profileToken, profile) -> {
                            lifetimeAsserts.add(LifetimeAssert.create(new Object()));
                            return new Object();
                        },
                        (object, profile) ->
                                lifetimeAsserts.add(LifetimeAssert.create(new Object())),
                        destroyAction);
        mMap.getForProfileToken(DEFAULT_TOKEN);
        addProfile(mProfile);

        // LifetimeAssert is enabled again afterwards.
        LifetimeAssert createdAfter = LifetimeAssert.create(new Object());
        assertNotNull(createdAfter);
        LifetimeAssert.destroy(createdAfter);
        return lifetimeAsserts;
    }

    private void addProfile(Profile profile) {
        // Like native, which loads the profile before notifying observers.
        mLoadedProfiles.add(profile);
        ProfileManager.onProfileAdded(profile);
    }

    private Object createObject(ProfileToken profileToken, @Nullable Profile profile) {
        mFactoryTokens.add(profileToken);
        mFactoryProfiles.add(profile);
        return new Object();
    }
}
