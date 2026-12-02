// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.init;

import static org.mockito.AdditionalMatchers.aryEq;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyBoolean;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import android.app.Activity;
import android.content.Intent;

import androidx.annotation.Nullable;

import org.junit.Assert;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.Captor;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.Robolectric;

import org.chromium.base.Callback;
import org.chromium.base.ContextUtils;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.CallbackHelper;
import org.chromium.chrome.browser.profiles.OtrProfileId;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileManager;
import org.chromium.chrome.browser.profiles.ProfileProvider;
import org.chromium.chrome.browser.profiles.ProfileResolver;
import org.chromium.chrome.browser.profiles.ProfileResolverJni;
import org.chromium.chrome.browser.profiles.ProfileTokenUtils;

/** Tests for ActivityProfileProviderInitializer. */
@RunWith(BaseRobolectricTestRunner.class)
public class ActivityProfileProviderTest {
    // Token bytes of mRegularProfile and of its off-the-record profile mOtrProfile. The content
    // doesn't matter; the resolver is mocked.
    private static final byte[] PROFILE_TOKEN_BYTES = {1};
    private static final byte[] OTR_PROFILE_TOKEN_BYTES = {2};

    @Rule public final MockitoRule mMockitoRule = MockitoJUnit.rule();
    @Mock private Profile mOriginalProfile;
    @Mock private Profile mRegularProfile;
    @Mock private Profile mOtrProfile;
    @Mock private ProfileResolver.Natives mProfileResolverNatives;
    @Captor private ArgumentCaptor<Callback<Profile>> mResolveCallbackCaptor;

    private ActivityLifecycleDispatcherImpl mLifecycleDispatcher;
    // The encoded tokens of mRegularProfile and mOtrProfile, as an Activity reads them from its
    // launching Intent.
    private String mProfileToken;
    private String mOtrProfileToken;

    @Before
    public void setUp() {
        Activity activity = Robolectric.buildActivity(Activity.class).get();
        mLifecycleDispatcher = new ActivityLifecycleDispatcherImpl(activity);
        ProfileResolverJni.setInstanceForTesting(mProfileResolverNatives);
        // mOtrProfile is an off-the-record profile of mRegularProfile.
        when(mRegularProfile.getOriginalProfile()).thenReturn(mRegularProfile);
        when(mOtrProfile.getOriginalProfile()).thenReturn(mRegularProfile);
        when(mProfileResolverNatives.tokenizeProfileToBytes(mRegularProfile))
                .thenReturn(PROFILE_TOKEN_BYTES);
        when(mProfileResolverNatives.tokenizeProfileToBytes(mOtrProfile))
                .thenReturn(OTR_PROFILE_TOKEN_BYTES);
        mProfileToken = getProfileToken(mRegularProfile);
        mOtrProfileToken = getProfileToken(mOtrProfile);
    }

    /** Returns the token an Activity launched for {@code profile} reads from its Intent. */
    private static String getProfileToken(Profile profile) {
        Intent intent = new Intent();
        intent.setClass(ContextUtils.getApplicationContext(), Activity.class);
        ProfileTokenUtils.addProfileToIntent(profile, intent);
        String profileToken = ProfileTokenUtils.getProfileToken(intent);
        Assert.assertNotNull(profileToken);
        return profileToken;
    }

    private ActivityProfileProvider createProvider(@Nullable String profileToken) {
        return new ActivityProfileProvider(mLifecycleDispatcher, profileToken);
    }

    @Test
    public void testProfileManager_AlreadyInitialized() {
        Assert.assertFalse(ProfileManager.isInitialized());
        ProfileManager.setLastUsedProfileForTesting(mOriginalProfile);
        Assert.assertTrue(ProfileManager.isInitialized());

        ActivityProfileProvider provider = createProvider(/* profileToken= */ null);
        Assert.assertNotNull(provider.get());
        Assert.assertEquals(mOriginalProfile, provider.get().getOriginalProfile());
        verify(mProfileResolverNatives, never()).resolveProfileFromBytes(any(), any());
    }

    @Test
    public void testProfileManager_DeferredInitialization() {
        ActivityProfileProvider provider = createProvider(/* profileToken= */ null);
        Assert.assertFalse(ProfileManager.isInitialized());
        ProfileManager.setLastUsedProfileForTesting(mOriginalProfile);
        Assert.assertTrue(ProfileManager.isInitialized());

        Assert.assertNotNull(provider.get());
        Assert.assertEquals(mOriginalProfile, provider.get().getOriginalProfile());
    }

    @Test
    public void testDestroyedBeforeProfileManagerInitialized() {
        ActivityProfileProvider provider = createProvider(/* profileToken= */ null);
        Assert.assertFalse(ProfileManager.isInitialized());
        mLifecycleDispatcher.dispatchOnDestroy();

        ProfileManager.setLastUsedProfileForTesting(mOriginalProfile);
        Assert.assertTrue(ProfileManager.isInitialized());

        Assert.assertNull(provider.get());
    }

    @Test
    public void testProfileToken_ResolvedAfterProfileManagerInitialized() {
        ActivityProfileProvider provider = createProvider(mProfileToken);
        verify(mProfileResolverNatives, never()).resolveProfileFromBytes(any(), any());

        ProfileManager.setLastUsedProfileForTesting(mOriginalProfile);
        verify(mProfileResolverNatives)
                .resolveProfileFromBytes(
                        aryEq(PROFILE_TOKEN_BYTES), mResolveCallbackCaptor.capture());
        Assert.assertNull(provider.get());

        mResolveCallbackCaptor.getValue().onResult(mRegularProfile);
        Assert.assertNotNull(provider.get());
        Assert.assertEquals(mRegularProfile, provider.get().getOriginalProfile());
    }

    @Test
    public void testProfileToken_ProfileManagerAlreadyInitialized() {
        ProfileManager.setLastUsedProfileForTesting(mOriginalProfile);

        ActivityProfileProvider provider = createProvider(mProfileToken);
        verify(mProfileResolverNatives)
                .resolveProfileFromBytes(
                        aryEq(PROFILE_TOKEN_BYTES), mResolveCallbackCaptor.capture());
        mResolveCallbackCaptor.getValue().onResult(mRegularProfile);

        Assert.assertEquals(mRegularProfile, provider.get().getOriginalProfile());
    }

    @Test
    public void testProfileToken_OffTheRecordTokenBindsOriginalProfile() {
        ProfileManager.setLastUsedProfileForTesting(mOriginalProfile);

        ActivityProfileProvider provider = createProvider(mOtrProfileToken);
        Assert.assertNull(provider.get());
        verify(mProfileResolverNatives)
                .resolveProfileFromBytes(
                        aryEq(OTR_PROFILE_TOKEN_BYTES), mResolveCallbackCaptor.capture());
        mResolveCallbackCaptor.getValue().onResult(mOtrProfile);

        // The token only selects the regular profile. The off-the-record profile of the provider
        // is still the one chosen by createOffTheRecordProfileId(), not the one of the token.
        Assert.assertEquals(mRegularProfile, provider.get().getOriginalProfile());
        Assert.assertNotEquals(mOtrProfile, provider.get().getOriginalProfile());
        provider.get().getOffTheRecordProfile(/* createIfNeeded= */ true);
        verify(mRegularProfile).getPrimaryOtrProfile(eq(true));
        verify(mOtrProfile, never()).getPrimaryOtrProfile(anyBoolean());
        verify(mOtrProfile, never()).getOffTheRecordProfile(any(), anyBoolean());
    }

    @Test
    public void testProfileToken_OffTheRecordTokenKeepsActivityOtrProfileId() {
        OtrProfileId otrProfileId = new OtrProfileId("blah");
        ProfileManager.setLastUsedProfileForTesting(mOriginalProfile);

        ActivityProfileProvider providerSupplier =
                new ActivityProfileProvider(mLifecycleDispatcher, mOtrProfileToken) {
                    @Nullable
                    @Override
                    protected OtrProfileId createOffTheRecordProfileId() {
                        return otrProfileId;
                    }
                };
        verify(mProfileResolverNatives)
                .resolveProfileFromBytes(
                        aryEq(OTR_PROFILE_TOKEN_BYTES), mResolveCallbackCaptor.capture());
        mResolveCallbackCaptor.getValue().onResult(mOtrProfile);

        ProfileProvider provider = providerSupplier.get();
        Assert.assertNotNull(provider);
        Assert.assertEquals(mRegularProfile, provider.getOriginalProfile());
        Assert.assertNotEquals(mOtrProfile, provider.getOriginalProfile());
        provider.getOffTheRecordProfile(/* createIfNeeded= */ false);
        verify(mRegularProfile).getOffTheRecordProfile(eq(otrProfileId), eq(false));
    }

    @Test
    public void testProfileToken_ProfileUnavailable() {
        ProfileManager.setLastUsedProfileForTesting(mOriginalProfile);

        ActivityProfileProvider provider = createProvider(mProfileToken);
        verify(mProfileResolverNatives)
                .resolveProfileFromBytes(
                        aryEq(PROFILE_TOKEN_BYTES), mResolveCallbackCaptor.capture());
        Assert.assertNull(provider.get());

        Callback<Profile> callback = mResolveCallbackCaptor.getValue();
        Assert.assertThrows(IllegalStateException.class, () -> callback.onResult(null));
        Assert.assertNull(provider.get());
    }

    @Test
    public void testProfileToken_MalformedToken() {
        ProfileManager.setLastUsedProfileForTesting(mOriginalProfile);

        Assert.assertThrows(IllegalStateException.class, () -> createProvider("not base64!"));
        verify(mProfileResolverNatives, never()).resolveProfileFromBytes(any(), any());
    }

    @Test
    public void testProfileToken_DestroyedBeforeResolved() {
        ProfileManager.setLastUsedProfileForTesting(mOriginalProfile);

        ActivityProfileProvider provider = createProvider(mProfileToken);
        verify(mProfileResolverNatives)
                .resolveProfileFromBytes(
                        aryEq(PROFILE_TOKEN_BYTES), mResolveCallbackCaptor.capture());
        mLifecycleDispatcher.dispatchOnDestroy();
        // Does not throw once the Activity is destroyed.
        mResolveCallbackCaptor.getValue().onResult(null);

        Assert.assertNull(provider.get());
    }

    @Test
    public void testIncognito_NoOtrProfileId() {
        ActivityProfileProvider providerSupplier = createProvider(/* profileToken= */ null);

        ProfileManager.setLastUsedProfileForTesting(mOriginalProfile);
        Assert.assertTrue(ProfileManager.isInitialized());

        ProfileProvider provider = providerSupplier.get();
        Assert.assertNotNull(provider);

        provider.getOffTheRecordProfile(false);
        verify(mOriginalProfile).getPrimaryOtrProfile(eq(false));

        provider.getOffTheRecordProfile(true);
        verify(mOriginalProfile).getPrimaryOtrProfile(eq(true));
    }

    @Test
    public void testIncognito_WithOtrProfileId() {
        OtrProfileId otrProfileId = new OtrProfileId("blah");
        CallbackHelper otrProfileIdHelper = new CallbackHelper();

        ActivityProfileProvider providerSupplier =
                new ActivityProfileProvider(mLifecycleDispatcher, /* profileToken= */ null) {
                    @Nullable
                    @Override
                    protected OtrProfileId createOffTheRecordProfileId() {
                        otrProfileIdHelper.notifyCalled();
                        return otrProfileId;
                    }
                };

        ProfileManager.setLastUsedProfileForTesting(mOriginalProfile);
        Assert.assertTrue(ProfileManager.isInitialized());

        ProfileProvider provider = providerSupplier.get();
        Assert.assertNotNull(provider);

        provider.getOriginalProfile();
        Assert.assertEquals(0, otrProfileIdHelper.getCallCount());

        provider.getOffTheRecordProfile(false);
        verify(mOriginalProfile).getOffTheRecordProfile(eq(otrProfileId), eq(false));

        provider.getOffTheRecordProfile(true);
        verify(mOriginalProfile).getOffTheRecordProfile(eq(otrProfileId), eq(true));
        Assert.assertEquals(1, otrProfileIdHelper.getCallCount());
    }
}
