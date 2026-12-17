// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.init;

import static org.mockito.AdditionalMatchers.aryEq;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyBoolean;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.clearInvocations;
import static org.mockito.Mockito.lenient;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import android.app.Activity;
import android.content.Intent;

import androidx.annotation.Nullable;

import org.junit.After;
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
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.preferences.ChromePreferenceKeys;
import org.chromium.chrome.browser.preferences.ChromeSharedPreferences;
import org.chromium.chrome.browser.profiles.OtrProfileId;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileManager;
import org.chromium.chrome.browser.profiles.ProfileProvider;
import org.chromium.chrome.browser.profiles.ProfileResolver;
import org.chromium.chrome.browser.profiles.ProfileResolverJni;
import org.chromium.chrome.browser.profiles.ProfileTokenUtils;
import org.chromium.chrome.browser.profiles.proto.ProfileTokenProtos.ProfileToken;

import java.util.Base64;

/** Tests for ActivityProfileProviderInitializer. */
@RunWith(BaseRobolectricTestRunner.class)
public class ActivityProfileProviderTest {
    private static final byte[] PROFILE_TOKEN_BYTES = buildProfileTokenBytes("Profile 1");
    private static final byte[] OTR_PROFILE_TOKEN_BYTES =
            buildOtrProfileTokenBytes(
                    "Profile 1", OtrProfileId.serialize(OtrProfileId.getPrimaryOtrProfileId()));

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
        lenient().when(mOriginalProfile.getBaseName()).thenReturn("Default");
        lenient().when(mRegularProfile.getBaseName()).thenReturn("Profile 1");
        when(mRegularProfile.getOriginalProfile()).thenReturn(mRegularProfile);
        when(mOtrProfile.getOriginalProfile()).thenReturn(mRegularProfile);
        when(mProfileResolverNatives.tokenizeProfileToBytes(mRegularProfile))
                .thenReturn(PROFILE_TOKEN_BYTES);
        when(mProfileResolverNatives.tokenizeProfileToBytes(mOtrProfile))
                .thenReturn(OTR_PROFILE_TOKEN_BYTES);
        mProfileToken = getProfileToken(mRegularProfile);
        mOtrProfileToken = getProfileToken(mOtrProfile);
    }

    @After
    public void tearDown() {
        ProfileManager.resetForTesting();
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
    @EnableFeatures(ChromeFeatureList.ANDROID_MULTIPROFILE)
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
    @EnableFeatures(ChromeFeatureList.ANDROID_MULTIPROFILE)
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
    @EnableFeatures(ChromeFeatureList.ANDROID_MULTIPROFILE)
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
    @EnableFeatures(ChromeFeatureList.ANDROID_MULTIPROFILE)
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
    @EnableFeatures(ChromeFeatureList.ANDROID_MULTIPROFILE)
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
    @EnableFeatures(ChromeFeatureList.ANDROID_MULTIPROFILE)
    public void testProfileToken_MalformedToken() {
        ProfileManager.setLastUsedProfileForTesting(mOriginalProfile);

        Assert.assertThrows(IllegalStateException.class, () -> createProvider("not base64!"));
        verify(mProfileResolverNatives, never()).resolveProfileFromBytes(any(), any());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_MULTIPROFILE)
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

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_MULTIPROFILE)
    public void testPreNativeBaseName_NullTokenStaysNullPreAndPostNative() {
        clearInvocations(mProfileResolverNatives);

        ActivityProfileProvider provider = createProvider(/* profileToken= */ null);
        Assert.assertEquals("Default", provider.getProfileToken().getRelativePath());
        Assert.assertNull(provider.get());

        ProfileManager.setLastUsedProfileForTesting(mOriginalProfile);
        Assert.assertNotNull(provider.get());
        Assert.assertEquals(mOriginalProfile, provider.get().getOriginalProfile());
        Assert.assertEquals("Default", provider.get().getOriginalProfile().getBaseName());
        Assert.assertEquals("Default", provider.getProfileToken().getRelativePath());
        verify(mProfileResolverNatives, never()).resolveProfileFromBytes(any(), any());
        verify(mProfileResolverNatives, never()).tokenizeProfileToBytes(any());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_MULTIPROFILE)
    public void testPreNativeBaseName_RegularTokenUsesRelativePathPreAndPostNative() {
        clearInvocations(mProfileResolverNatives);
        ProfileManager.setLastUsedProfileForTesting(mOriginalProfile);
        when(mRegularProfile.getBaseName()).thenReturn("Profile 2");
        String encodedToken = encodeProfileToken("Profile 2");
        byte[] expectedTokenBytes = buildProfileTokenBytes("Profile 2");

        ActivityProfileProvider provider = createProvider(encodedToken);
        Assert.assertEquals("Profile 2", provider.getProfileToken().getRelativePath());

        verify(mProfileResolverNatives)
                .resolveProfileFromBytes(
                        aryEq(expectedTokenBytes), mResolveCallbackCaptor.capture());
        mResolveCallbackCaptor.getValue().onResult(mRegularProfile);
        Assert.assertNotNull(provider.get());
        Assert.assertEquals(mRegularProfile, provider.get().getOriginalProfile());
        Assert.assertEquals("Profile 2", provider.getProfileToken().getRelativePath());
        verify(mProfileResolverNatives, never()).tokenizeProfileToBytes(any());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_MULTIPROFILE)
    public void testPreNativeBaseName_OffTheRecordTokenUsesOriginalRelativePath() {
        clearInvocations(mProfileResolverNatives);
        ProfileManager.setLastUsedProfileForTesting(mOriginalProfile);
        when(mRegularProfile.getBaseName()).thenReturn("Profile 2");
        String otrId = OtrProfileId.serialize(OtrProfileId.getPrimaryOtrProfileId());
        byte[] expectedTokenBytes = buildOtrProfileTokenBytes("Profile 2", otrId);
        String encodedToken = encodeOtrProfileToken("Profile 2", otrId);

        ActivityProfileProvider provider = createProvider(encodedToken);
        Assert.assertEquals("Profile 2", provider.getProfileToken().getRelativePath());

        verify(mProfileResolverNatives)
                .resolveProfileFromBytes(
                        aryEq(expectedTokenBytes), mResolveCallbackCaptor.capture());
        mResolveCallbackCaptor.getValue().onResult(mOtrProfile);
        Assert.assertNotNull(provider.get());
        Assert.assertEquals(mRegularProfile, provider.get().getOriginalProfile());
        Assert.assertEquals("Profile 2", provider.getProfileToken().getRelativePath());
        verify(mOtrProfile).getOriginalProfile();
        verify(mRegularProfile).getBaseName();
        verify(mOtrProfile, never()).getBaseName();
        verify(mProfileResolverNatives, never()).tokenizeProfileToBytes(any());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_MULTIPROFILE)
    public void testPreNativeBaseName_InvalidTokenFailsFastInConstructor() {
        String emptyRelativePathToken = encodeProfileToken("");

        Assert.assertThrows(IllegalStateException.class, () -> createProvider("not base64!"));
        Assert.assertThrows(IllegalStateException.class, () -> createProvider(""));
        Assert.assertThrows(
                IllegalStateException.class, () -> createProvider(emptyRelativePathToken));

        ProfileManager.setLastUsedProfileForTesting(mOriginalProfile);
        Assert.assertThrows(IllegalStateException.class, () -> createProvider(""));
        Assert.assertThrows(
                IllegalStateException.class, () -> createProvider(emptyRelativePathToken));
        verify(mProfileResolverNatives, never()).resolveProfileFromBytes(any(), any());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_MULTIPROFILE)
    public void testPreNativeProfileToken_TokenUsesItsOriginalProfile() {
        ChromeSharedPreferences.getInstance()
                .writeString(
                        ChromePreferenceKeys.PROFILES_LAST_USED_PROFILE_BASE_NAME, "Profile 3");
        String otrId = OtrProfileId.serialize(OtrProfileId.getPrimaryOtrProfileId());

        ProfileToken token = createProvider(encodeProfileToken("Profile 2")).getProfileToken();
        ProfileToken otrToken =
                createProvider(encodeOtrProfileToken("Profile 2", otrId)).getProfileToken();

        Assert.assertEquals("Profile 2", token.getRelativePath());
        Assert.assertEquals("", token.getOtrProfileId());
        Assert.assertEquals("Profile 2", otrToken.getRelativePath());
        Assert.assertEquals("", otrToken.getOtrProfileId());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_MULTIPROFILE)
    public void testPreNativeProfileToken_NoTokenUsesLastUsedProfile() {
        ChromeSharedPreferences.getInstance()
                .writeString(
                        ChromePreferenceKeys.PROFILES_LAST_USED_PROFILE_BASE_NAME, "Profile 3");

        ActivityProfileProvider provider = createProvider(/* profileToken= */ null);

        Assert.assertEquals("Profile 3", provider.getProfileToken().getRelativePath());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_MULTIPROFILE)
    public void testPreNativeProfileToken_NoTokenOrLastUsedProfileUsesDefault() {
        ActivityProfileProvider provider = createProvider(/* profileToken= */ null);

        Assert.assertEquals("Default", provider.getProfileToken().getRelativePath());
    }

    @Test
    @DisableFeatures(ChromeFeatureList.ANDROID_MULTIPROFILE)
    public void testPreNativeProfileToken_MultiprofileDisabledUsesDefault() {
        ChromeSharedPreferences.getInstance()
                .writeString(
                        ChromePreferenceKeys.PROFILES_LAST_USED_PROFILE_BASE_NAME, "Profile 3");

        ActivityProfileProvider provider = createProvider(encodeProfileToken("Profile 2"));

        Assert.assertEquals("Default", provider.getProfileToken().getRelativePath());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_MULTIPROFILE)
    public void testSetProfileProvider_NoTokenBaseNameMismatchThrowsIllegalStateException() {
        ChromeSharedPreferences.getInstance()
                .writeString(
                        ChromePreferenceKeys.PROFILES_LAST_USED_PROFILE_BASE_NAME, "Profile 3");
        ProfileManager.setLastUsedProfileForTesting(mOriginalProfile);

        Assert.assertThrows(
                IllegalStateException.class, () -> createProvider(/* profileToken= */ null));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_MULTIPROFILE)
    public void testSetProfileProvider_BaseNameMismatchThrowsIllegalStateException() {
        ProfileManager.setLastUsedProfileForTesting(mOriginalProfile);
        when(mRegularProfile.getBaseName()).thenReturn("Profile 2");
        String encodedToken = encodeProfileToken("Profile 1");
        byte[] expectedTokenBytes = buildProfileTokenBytes("Profile 1");

        ActivityProfileProvider provider = createProvider(encodedToken);
        Assert.assertEquals("Profile 1", provider.getProfileToken().getRelativePath());

        verify(mProfileResolverNatives)
                .resolveProfileFromBytes(
                        aryEq(expectedTokenBytes), mResolveCallbackCaptor.capture());
        Callback<Profile> callback = mResolveCallbackCaptor.getValue();
        Assert.assertThrows(IllegalStateException.class, () -> callback.onResult(mRegularProfile));
        Assert.assertNull(provider.get());
        Assert.assertEquals("Profile 1", provider.getProfileToken().getRelativePath());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_MULTIPROFILE)
    public void testSetProfileProvider_EmptyOrNullResolvedBaseNameThrowsIllegalStateException() {
        ProfileManager.setLastUsedProfileForTesting(mOriginalProfile);
        String encodedToken = encodeProfileToken("Profile 1");
        byte[] expectedTokenBytes = buildProfileTokenBytes("Profile 1");

        when(mRegularProfile.getBaseName()).thenReturn("");
        ActivityProfileProvider emptyProvider = createProvider(encodedToken);
        verify(mProfileResolverNatives)
                .resolveProfileFromBytes(
                        aryEq(expectedTokenBytes), mResolveCallbackCaptor.capture());
        Callback<Profile> emptyCallback = mResolveCallbackCaptor.getValue();
        Assert.assertThrows(
                IllegalStateException.class, () -> emptyCallback.onResult(mRegularProfile));
        Assert.assertNull(emptyProvider.get());
        Assert.assertEquals("Profile 1", emptyProvider.getProfileToken().getRelativePath());

        clearInvocations(mProfileResolverNatives);
        when(mRegularProfile.getBaseName()).thenReturn(null);
        ActivityProfileProvider nullProvider = createProvider(encodedToken);
        verify(mProfileResolverNatives)
                .resolveProfileFromBytes(
                        aryEq(expectedTokenBytes), mResolveCallbackCaptor.capture());
        Callback<Profile> nullCallback = mResolveCallbackCaptor.getValue();
        Assert.assertThrows(
                IllegalStateException.class, () -> nullCallback.onResult(mRegularProfile));
        Assert.assertNull(nullProvider.get());
        Assert.assertEquals("Profile 1", nullProvider.getProfileToken().getRelativePath());
    }

    @Test
    @DisableFeatures(ChromeFeatureList.ANDROID_MULTIPROFILE)
    public void testPreNativeBaseName_FlagDisabledReturnsNullAndSkipsTokenParsing() {
        String encodedToken = encodeProfileToken("Profile 1");
        ActivityProfileProvider validTokenProvider = createProvider(encodedToken);
        Assert.assertEquals("Default", validTokenProvider.getProfileToken().getRelativePath());

        ActivityProfileProvider invalidTokenProvider = createProvider("not base64!");
        Assert.assertEquals("Default", invalidTokenProvider.getProfileToken().getRelativePath());
        invalidTokenProvider.onDestroy();

        ActivityProfileProvider emptyTokenProvider = createProvider("");
        Assert.assertEquals("Default", emptyTokenProvider.getProfileToken().getRelativePath());
        emptyTokenProvider.onDestroy();
        verify(mProfileResolverNatives, never()).resolveProfileFromBytes(any(), any());

        ProfileManager.setLastUsedProfileForTesting(mOriginalProfile);
        verify(mProfileResolverNatives, never()).resolveProfileFromBytes(any(), any());
        Assert.assertEquals("Default", validTokenProvider.getProfileToken().getRelativePath());
        Assert.assertNotNull(validTokenProvider.get());
        Assert.assertEquals(mOriginalProfile, validTokenProvider.get().getOriginalProfile());
        verify(mRegularProfile, never()).getBaseName();

        ActivityProfileProvider legacyProvider = createProvider(/* profileToken= */ null);
        Assert.assertEquals("Default", legacyProvider.getProfileToken().getRelativePath());
        Assert.assertNotNull(legacyProvider.get());
        Assert.assertEquals(mOriginalProfile, legacyProvider.get().getOriginalProfile());
        verify(mOriginalProfile, never()).getBaseName();
    }

    @Test
    @DisableFeatures(ChromeFeatureList.ANDROID_MULTIPROFILE)
    public void testProfileToken_FlagDisabledIgnoresTokenAndUsesRegularProfile() {
        ProfileManager.setLastUsedProfileForTesting(mOriginalProfile);

        ActivityProfileProvider provider = createProvider(encodeProfileToken("Profile 1"));
        Assert.assertEquals("Default", provider.getProfileToken().getRelativePath());
        Assert.assertNotNull(provider.get());
        Assert.assertEquals(mOriginalProfile, provider.get().getOriginalProfile());

        ActivityProfileProvider malformedTokenProvider = createProvider("not base64!");
        Assert.assertEquals("Default", malformedTokenProvider.getProfileToken().getRelativePath());
        Assert.assertNotNull(malformedTokenProvider.get());
        Assert.assertEquals(mOriginalProfile, malformedTokenProvider.get().getOriginalProfile());
        verify(mProfileResolverNatives, never()).resolveProfileFromBytes(any(), any());
        verify(mOriginalProfile, never()).getBaseName();
    }

    private static byte[] buildProfileTokenBytes(String relativePath) {
        return ProfileToken.newBuilder().setRelativePath(relativePath).build().toByteArray();
    }

    private static byte[] buildOtrProfileTokenBytes(String relativePath, String otrProfileId) {
        return ProfileToken.newBuilder()
                .setRelativePath(relativePath)
                .setOtrProfileId(otrProfileId)
                .build()
                .toByteArray();
    }

    private static String encodeProfileToken(String relativePath) {
        return encodeTokenBytes(buildProfileTokenBytes(relativePath));
    }

    private static String encodeOtrProfileToken(String relativePath, String otrProfileId) {
        return encodeTokenBytes(buildOtrProfileTokenBytes(relativePath, otrProfileId));
    }

    private static String encodeTokenBytes(byte[] tokenBytes) {
        return Base64.getUrlEncoder().withoutPadding().encodeToString(tokenBytes);
    }
}
