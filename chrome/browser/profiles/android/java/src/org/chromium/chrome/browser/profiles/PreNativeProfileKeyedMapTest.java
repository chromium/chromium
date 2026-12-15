// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.profiles;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNotSame;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertSame;
import static org.junit.Assert.assertThrows;
import static org.junit.Assert.assertTrue;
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
import org.chromium.chrome.browser.preferences.ChromePreferenceKeys;
import org.chromium.chrome.browser.preferences.ChromeSharedPreferences;

import java.util.ArrayList;
import java.util.Arrays;
import java.util.List;

/** Unit tests for {@link PreNativeProfileKeyedMap}. */
@RunWith(BaseRobolectricTestRunner.class)
@EnableFeatures(ChromeFeatureList.ANDROID_MULTIPROFILE)
public class PreNativeProfileKeyedMapTest {
    private static final String DEFAULT_PROFILE = "Default";
    private static final String OTHER_PROFILE = "Profile 1";

    @Rule public final MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private Profile mProfile;
    @Mock private Profile mIncognitoProfile;
    @Mock private Profile mOtherProfile;
    @Mock private Destroyable mDestroyable;

    private final List<Object> mDestroyedObjects = new ArrayList<>();
    private final List<@Nullable Profile> mFactoryProfiles = new ArrayList<>();
    private final List<Profile> mProfileInitializedProfiles = new ArrayList<>();

    private PreNativeProfileKeyedMap<Object> mMap;

    @Before
    public void setUp() {
        ProfileManager.resetForTesting();
        setLastUsedProfile(DEFAULT_PROFILE);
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
    public void testPreNativeInstanceMovesToLastUsedProfile() {
        testPreNativeInstanceImpl(/* lastUsedProfile= */ DEFAULT_PROFILE, /* expectMoved= */ true);
    }

    @Test
    public void testPreNativeInstanceIsDestroyedForOtherProfile() {
        testPreNativeInstanceImpl(/* lastUsedProfile= */ OTHER_PROFILE, /* expectMoved= */ false);
    }

    @Test
    public void testPreNativeInstanceIsDestroyedWithoutRecordedLastUsedProfile() {
        testPreNativeInstanceImpl(/* lastUsedProfile= */ null, /* expectMoved= */ false);
    }

    @Test
    public void testPreNativeInstanceKeepsLastUsedProfileFromCreation() {
        setLastUsedProfile(OTHER_PROFILE);
        Object preNativeInstance = mMap.getForProfile(null);
        setLastUsedProfile(DEFAULT_PROFILE);

        ProfileManager.onProfileAdded(mProfile);

        assertEquals(List.of(preNativeInstance), mDestroyedObjects);
    }

    @Test
    public void testPreNativeInstanceIsCreatedOnce() {
        Object preNativeInstance = mMap.getForProfile(null);

        assertSame(preNativeInstance, mMap.getForProfile(null));
        assertEquals(1, mFactoryProfiles.size());
        assertNull(mFactoryProfiles.get(0));
    }

    @Test
    public void testPreNativeInstanceIgnoresOffTheRecordProfile() {
        Object preNativeInstance = mMap.getForProfile(null);

        ProfileManager.onProfileAdded(mIncognitoProfile);
        assertTrue(mDestroyedObjects.isEmpty());
        ProfileManager.onProfileAdded(mProfile);

        assertSame(preNativeInstance, mMap.getForProfile(mProfile));
        assertTrue(mDestroyedObjects.isEmpty());
        assertEquals(List.of(mProfile), mProfileInitializedProfiles);
    }

    @Test
    public void testPreNativeInstanceMovesWhenEarlierObserverRequestsProfile() {
        testEarlierObserverImpl(/* addedProfile= */ mProfile, /* expectMoved= */ true);
    }

    @Test
    public void testPreNativeInstanceIsNotMovedToOtherRequestedProfile() {
        testEarlierObserverImpl(/* addedProfile= */ mOtherProfile, /* expectMoved= */ false);
    }

    @Test
    public void testMovedPreNativeInstanceIsSharedWithOffTheRecordProfile() {
        recreateMap(ProfileKeyedMap.ProfileSelection.REDIRECTED_TO_ORIGINAL);
        Object preNativeInstance = mMap.getForProfile(null);

        ProfileManager.onProfileAdded(mProfile);

        assertSame(preNativeInstance, mMap.getForProfile(mIncognitoProfile));
        assertTrue(mDestroyedObjects.isEmpty());
    }

    @Test
    public void testPreNativeInstanceIsSharedWithRequestedOffTheRecordProfile() {
        testOffTheRecordProfileRequestImpl(
                ProfileKeyedMap.ProfileSelection.REDIRECTED_TO_ORIGINAL, /* expectShared= */ true);
    }

    @Test
    public void testPreNativeInstanceMovesWhenOffTheRecordProfileIsRequested() {
        testOffTheRecordProfileRequestImpl(
                ProfileKeyedMap.ProfileSelection.OWN_INSTANCE, /* expectShared= */ false);
    }

    @Test
    public void testObjectIsCreatedLazilyWithoutPreNativeInstance() {
        ProfileManager.onProfileAdded(mProfile);
        assertTrue(mFactoryProfiles.isEmpty());

        Object object = mMap.getForProfile(mProfile);

        assertSame(object, mMap.getForProfile(mProfile));
        assertEquals(List.of(mProfile), mFactoryProfiles);
        assertTrue(mProfileInitializedProfiles.isEmpty());
    }

    @Test
    public void testMovedPreNativeInstanceIsDestroyedWithProfile() {
        Object preNativeInstance = mMap.getForProfile(null);
        ProfileManager.onProfileAdded(mProfile);
        assertTrue(mDestroyedObjects.isEmpty());

        ProfileManager.onProfileDestroyed(mProfile);

        assertEquals(List.of(preNativeInstance), mDestroyedObjects);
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
        Object preNativeInstance = mMap.getForProfile(null);

        ProfileManager.onProfileAdded(mProfile);

        assertEquals(List.of(preNativeInstance), profileInitializedObjects);
        // The pre-native instance is already in the map when the action is called.
        assertEquals(List.of(preNativeInstance), requestedObjects);
    }

    @Test
    public void testLaterProfileIsIgnoredOncePreNativeInstanceMoved() {
        Object preNativeInstance = mMap.getForProfile(null);
        ProfileManager.onProfileAdded(mProfile);

        ProfileManager.onProfileAdded(mOtherProfile);

        assertTrue(mDestroyedObjects.isEmpty());
        assertSame(preNativeInstance, mMap.getForProfile(mProfile));
        // The map stopped observing the ProfileManager.
        verifyNoInteractions(mOtherProfile);
    }

    @Test
    public void testDestroyDestroysPreNativeInstanceAndProfileObjects() {
        Object preNativeInstance = mMap.getForProfile(null);
        Object otherObject = mMap.getForProfile(mOtherProfile);

        mMap.destroy();
        ProfileManager.onProfileAdded(mProfile);

        assertEquals(2, mDestroyedObjects.size());
        assertTrue(mDestroyedObjects.contains(preNativeInstance));
        assertTrue(mDestroyedObjects.contains(otherObject));
        // The map stopped observing the ProfileManager.
        verifyNoInteractions(mProfile);
    }

    @Test
    public void testMapOfDestroyables() {
        PreNativeProfileKeyedMap<Destroyable> map =
                PreNativeProfileKeyedMap.createMapOfDestroyablesForTesting(profile -> mDestroyable);
        map.getForProfile(null);

        map.destroy();

        verify(mDestroyable).destroy();
    }

    @Test
    public void testNullProfileIsNotAllowedOnceFirstProfileIsAdded() {
        ProfileManager.onProfileAdded(mProfile);

        assertThrows(IllegalStateException.class, () -> mMap.getForProfile(null));
    }

    @Test
    @DisableFeatures(ChromeFeatureList.ANDROID_MULTIPROFILE)
    public void testSingleInstanceForAllProfilesWithoutMultiprofile() {
        Object singleInstance = mMap.getForProfile(null);

        ProfileManager.onProfileAdded(mProfile);
        ProfileManager.onProfileAdded(mOtherProfile);

        assertSame(singleInstance, mMap.getForProfile(null));
        assertSame(singleInstance, mMap.getForProfile(mProfile));
        assertSame(singleInstance, mMap.getForProfile(mIncognitoProfile));
        assertSame(singleInstance, mMap.getForProfile(mOtherProfile));
        assertEquals(1, mFactoryProfiles.size());
        assertNull(mFactoryProfiles.get(0));
        assertTrue(mDestroyedObjects.isEmpty());
        // Only initialized for the first profile added.
        assertEquals(List.of(mProfile), mProfileInitializedProfiles);
    }

    @Test
    @DisableFeatures(ChromeFeatureList.ANDROID_MULTIPROFILE)
    public void testSingleInstanceIsInitializedForFirstRequestedProfileWithoutMultiprofile() {
        Object singleInstance = mMap.getForProfile(mIncognitoProfile);

        mMap.getForProfile(mOtherProfile);
        ProfileManager.onProfileAdded(mOtherProfile);

        assertSame(singleInstance, mMap.getForProfile(null));
        // Initialized once, with the original profile of the first requested profile.
        assertEquals(List.of(mProfile), mProfileInitializedProfiles);
    }

    @Test
    @DisableFeatures(ChromeFeatureList.ANDROID_MULTIPROFILE)
    public void testSingleInstanceCreatedAfterFirstProfileWaitsForProfileWithoutMultiprofile() {
        ProfileManager.onProfileAdded(mProfile);
        Object singleInstance = mMap.getForProfile(null);
        assertTrue(mProfileInitializedProfiles.isEmpty());

        assertSame(singleInstance, mMap.getForProfile(mProfile));

        assertEquals(List.of(mProfile), mProfileInitializedProfiles);
    }

    @Test
    @DisableFeatures(ChromeFeatureList.ANDROID_MULTIPROFILE)
    public void testDestroyBeforeSingleInstanceIsInitializedWithoutMultiprofile() {
        Object singleInstance = mMap.getForProfile(null);

        mMap.destroy();
        ProfileManager.onProfileAdded(mProfile);

        assertEquals(List.of(singleInstance), mDestroyedObjects);
        assertTrue(mProfileInitializedProfiles.isEmpty());
        // The map stopped observing the ProfileManager.
        verifyNoInteractions(mProfile);
    }

    @Test
    @DisableFeatures(ChromeFeatureList.ANDROID_MULTIPROFILE)
    public void testSingleInstanceIsNotInitializedByProfileAddedDuringDestroyWithoutMultiprofile() {
        mMap.destroy();
        mMap =
                new PreNativeProfileKeyedMap<>(
                        this::createObject,
                        this::recordProfileInitialized,
                        object -> {
                            mDestroyedObjects.add(object);
                            ProfileManager.onProfileAdded(mProfile);
                        });
        Object singleInstance = mMap.getForProfile(null);

        mMap.destroy();

        assertEquals(List.of(singleInstance), mDestroyedObjects);
        assertTrue(mProfileInitializedProfiles.isEmpty());
    }

    @Test
    @DisableFeatures(ChromeFeatureList.ANDROID_MULTIPROFILE)
    public void testSingleInstanceIsOnlyDestroyedWithMapWithoutMultiprofile() {
        ProfileManager.onProfileAdded(mProfile);
        Object singleInstance = mMap.getForProfile(mProfile);

        ProfileManager.onProfileDestroyed(mProfile);

        assertTrue(mDestroyedObjects.isEmpty());
        assertSame(singleInstance, mMap.getForProfile(null));
        assertEquals(1, mFactoryProfiles.size());
        assertNull(mFactoryProfiles.get(0));

        mMap.destroy();

        assertEquals(List.of(singleInstance), mDestroyedObjects);
        assertEquals(List.of(mProfile), mProfileInitializedProfiles);
    }

    @Test
    public void testLifetimeAssertIsDisabledWithDestroyAction() {
        Assume.assumeTrue(BuildConfig.ENABLE_ASSERTS);

        List<@Nullable LifetimeAssert> lifetimeAsserts =
                createLifetimeAssertsInFactoryAndAction(mDestroyedObjects::add);

        // Created for the pre-native instance, and when it is moved to its profile.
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

    private void testPreNativeInstanceImpl(@Nullable String lastUsedProfile, boolean expectMoved) {
        setLastUsedProfile(lastUsedProfile);
        Object preNativeInstance = mMap.getForProfile(null);

        ProfileManager.onProfileAdded(mProfile);

        assertEquals(expectMoved ? List.of() : List.of(preNativeInstance), mDestroyedObjects);
        Object profileObject = mMap.getForProfile(mProfile);
        if (expectMoved) {
            assertSame(preNativeInstance, profileObject);
        } else {
            assertNotSame(preNativeInstance, profileObject);
        }
        assertEquals(expectMoved ? List.of(mProfile) : List.of(), mProfileInitializedProfiles);
    }

    private void testOffTheRecordProfileRequestImpl(
            @ProfileKeyedMap.ProfileSelection int profileSelection, boolean expectShared) {
        recreateMap(profileSelection);
        Object preNativeInstance = mMap.getForProfile(null);

        Object incognitoObject = mMap.getForProfile(mIncognitoProfile);
        ProfileManager.onProfileAdded(mProfile);

        if (expectShared) {
            assertSame(preNativeInstance, incognitoObject);
        } else {
            assertNotSame(preNativeInstance, incognitoObject);
        }
        assertSame(preNativeInstance, mMap.getForProfile(mProfile));
        assertTrue(mDestroyedObjects.isEmpty());
        // The pre-native instance is moved to the original profile in both cases.
        assertEquals(List.of(mProfile), mProfileInitializedProfiles);
    }

    private void testEarlierObserverImpl(Profile addedProfile, boolean expectMoved) {
        List<Object> requestedObjects = new ArrayList<>();
        ProfileManager.addObserver(
                new ProfileManager.Observer() {
                    @Override
                    public void onProfileAdded(Profile profile) {
                        requestedObjects.add(mMap.getForProfile(profile));
                    }

                    @Override
                    public void onProfileDestroyed(Profile profile) {}
                });
        Object preNativeInstance = mMap.getForProfile(null);

        ProfileManager.onProfileAdded(addedProfile);

        assertEquals(1, requestedObjects.size());
        if (expectMoved) {
            assertSame(preNativeInstance, requestedObjects.get(0));
            assertTrue(mDestroyedObjects.isEmpty());
            assertEquals(List.of(addedProfile), mProfileInitializedProfiles);
        } else {
            assertNotSame(preNativeInstance, requestedObjects.get(0));
            assertEquals(List.of(preNativeInstance), mDestroyedObjects);
            assertTrue(mProfileInitializedProfiles.isEmpty());
        }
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
                        profile -> {
                            lifetimeAsserts.add(LifetimeAssert.create(new Object()));
                            return new Object();
                        },
                        (object, profile) ->
                                lifetimeAsserts.add(LifetimeAssert.create(new Object())),
                        destroyAction);
        mMap.getForProfile(null);
        ProfileManager.onProfileAdded(mProfile);

        // LifetimeAssert is enabled again afterwards.
        LifetimeAssert createdAfter = LifetimeAssert.create(new Object());
        assertNotNull(createdAfter);
        LifetimeAssert.destroy(createdAfter);
        return lifetimeAsserts;
    }

    private Object createObject(@Nullable Profile profile) {
        mFactoryProfiles.add(profile);
        return new Object();
    }

    private void setLastUsedProfile(@Nullable String baseName) {
        ChromeSharedPreferences.getInstance()
                .writeString(ChromePreferenceKeys.PROFILES_LAST_USED_PROFILE_BASE_NAME, baseName);
    }
}
