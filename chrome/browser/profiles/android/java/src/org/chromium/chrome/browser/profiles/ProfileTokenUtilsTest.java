// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.profiles;

import static org.junit.Assert.assertArrayEquals;
import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotEquals;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertThrows;
import static org.junit.Assert.assertTrue;
import static org.mockito.AdditionalMatchers.aryEq;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import android.app.PendingIntent;
import android.content.Context;
import android.content.Intent;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.Captor;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;

import org.chromium.base.Callback;
import org.chromium.base.ContextUtils;
import org.chromium.base.IntentUtils;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.profiles.proto.ProfileTokenProtos.ProfileToken;
import org.chromium.ui.base.TestActivity;

import java.nio.charset.StandardCharsets;
import java.util.Arrays;
import java.util.Base64;
import java.util.concurrent.atomic.AtomicReference;

/** Tests for {@link ProfileTokenUtils}. */
@RunWith(BaseRobolectricTestRunner.class)
public class ProfileTokenUtilsTest {
    // The token of a "Default" Profile (see ProfileResolverTest), and its encoded form.
    private static final String LEGACY_TOKEN = "\n\u0007Default";
    private static final byte[] TOKEN_BYTES = LEGACY_TOKEN.getBytes(StandardCharsets.UTF_8);
    private static final String ENCODED_TOKEN = "CgdEZWZhdWx0";
    private static final byte[] OTHER_TOKEN_BYTES =
            "\n\tProfile 1".getBytes(StandardCharsets.UTF_8);
    private static final String OTHER_ENCODED_TOKEN = encodeBytes(OTHER_TOKEN_BYTES);

    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private ProfileResolver.Natives mProfileResolverNatives;
    @Mock private Profile mProfile;
    @Mock private Profile mOtherProfile;
    @Mock private Profile mOtrProfile;
    @Captor private ArgumentCaptor<Callback<Profile>> mCallbackArgumentCaptor;

    @Before
    public void setUp() {
        ProfileResolverJni.setInstanceForTesting(mProfileResolverNatives);
        when(mProfile.getBaseName()).thenReturn("Default");
        when(mOtherProfile.getBaseName()).thenReturn("Profile 1");
        when(mOtrProfile.getBaseName()).thenReturn("Default");
        when(mOtrProfile.getOtrProfileId()).thenReturn(OtrProfileId.getPrimaryOtrProfileId());
        when(mProfile.getOriginalProfile()).thenReturn(mProfile);
        when(mOtherProfile.getOriginalProfile()).thenReturn(mOtherProfile);
        when(mOtrProfile.getOriginalProfile()).thenReturn(mProfile);
    }

    @Test
    public void testHasProfileToken() {
        Intent intent = createIntent();
        assertFalse(ProfileTokenUtils.hasProfileToken(intent));

        intent.putExtra(ProfileTokenUtils.Constants.PROFILE_TOKEN_EXTRA, ENCODED_TOKEN);
        assertFalse(ProfileTokenUtils.hasProfileToken(intent));

        IntentUtils.addTrustedIntentExtras(intent);
        assertTrue(ProfileTokenUtils.hasProfileToken(intent));
    }

    @Test
    public void testHasProfileToken_LegacyToken() {
        Intent intent = createIntent();
        IntentUtils.addTrustedIntentExtras(intent);
        intent.putExtra(ProfileTokenUtils.Constants.LEGACY_PROFILE_TOKEN_EXTRA, LEGACY_TOKEN);
        assertTrue(ProfileTokenUtils.hasProfileToken(intent));
    }

    @Test
    public void testGetProfileToken_AddedProfile() {
        Intent intent = createIntent();
        ProfileTokenUtils.addProfileToIntent(mProfile, intent);
        assertEquals(ENCODED_TOKEN, ProfileTokenUtils.getProfileToken(intent));
    }

    @Test
    public void testGetProfileToken_LegacyToken() {
        Intent intent = createIntent();
        IntentUtils.addTrustedIntentExtras(intent);
        intent.putExtra(ProfileTokenUtils.Constants.LEGACY_PROFILE_TOKEN_EXTRA, LEGACY_TOKEN);
        assertNull(ProfileTokenUtils.getProfileToken(intent));
    }

    @Test
    public void testCopyProfileToken() {
        Intent from = createIntent();
        ProfileTokenUtils.addProfileToIntent(mProfile, from);

        Intent to = createIntent();
        ProfileTokenUtils.copyProfileToken(from, to);
        assertTrue(ProfileTokenUtils.hasProfileToken(to));
        assertTrue(IntentUtils.isTrustedIntentFromSelf(to));
        assertEquals(ENCODED_TOKEN, ProfileTokenUtils.getProfileToken(to));
        assertEquals(ENCODED_TOKEN, to.getIdentifier());
    }

    @Test
    public void testCopyProfileToken_NoToken() {
        Intent from = createIntent();
        IntentUtils.addTrustedIntentExtras(from);

        Intent to = createIntent();
        ProfileTokenUtils.copyProfileToken(from, to);
        assertFalse(to.hasExtra(ProfileTokenUtils.Constants.PROFILE_TOKEN_EXTRA));
        assertFalse(IntentUtils.isTrustedIntentFromSelf(to));
    }

    @Test
    public void testCopyProfileToken_UntrustedIntent() {
        Intent from = createIntent();
        from.putExtra(ProfileTokenUtils.Constants.PROFILE_TOKEN_EXTRA, ENCODED_TOKEN);

        Intent to = createIntent();
        ProfileTokenUtils.copyProfileToken(from, to);
        assertFalse(to.hasExtra(ProfileTokenUtils.Constants.PROFILE_TOKEN_EXTRA));
        assertFalse(IntentUtils.isTrustedIntentFromSelf(to));
    }

    @Test
    public void testResolveProfileToken() {
        AtomicReference<Profile> resolvedProfile = new AtomicReference<>();
        ProfileTokenUtils.resolveProfileToken(ENCODED_TOKEN, resolvedProfile::set);
        verify(mProfileResolverNatives)
                .resolveProfileFromBytes(aryEq(TOKEN_BYTES), mCallbackArgumentCaptor.capture());
        mCallbackArgumentCaptor.getValue().onResult(mProfile);
        assertEquals(mProfile, resolvedProfile.get());
    }

    @Test
    public void testResolveProfileToken_MalformedToken() {
        AtomicReference<Profile> resolvedProfile = new AtomicReference<>(mProfile);
        ProfileTokenUtils.resolveProfileToken("not base64!", resolvedProfile::set);
        assertNull(resolvedProfile.get());
        verify(mProfileResolverNatives, never()).resolveProfileFromBytes(any(), any());
    }

    @Test
    public void testAddProfileToIntent() {
        Intent intent = createIntent();
        assertFalse(IntentUtils.isTrustedIntentFromSelf(intent));

        ProfileTokenUtils.addProfileToIntent(mProfile, intent);
        assertTrue(ProfileTokenUtils.hasProfileToken(intent));
        assertTrue(IntentUtils.isTrustedIntentFromSelf(intent));
        // Encoded tokens are persisted, so the encoding must not change.
        assertEquals(
                ENCODED_TOKEN,
                intent.getStringExtra(ProfileTokenUtils.Constants.PROFILE_TOKEN_EXTRA));
        assertEquals(ENCODED_TOKEN, intent.getIdentifier());
        assertFalse(intent.hasExtra(ProfileTokenUtils.Constants.LEGACY_PROFILE_TOKEN_EXTRA));
    }

    @Test(expected = AssertionError.class)
    public void testRetrieveProfileFromIntent_UntrustedIntent() {
        Intent intent = createIntent();
        intent.putExtra(ProfileTokenUtils.Constants.PROFILE_TOKEN_EXTRA, ENCODED_TOKEN);
        assertFalse(ProfileTokenUtils.hasProfileToken(intent));

        ProfileTokenUtils.retrieveProfileFromIntent(intent, profile -> {});
    }

    @Test
    public void testRetrieveProfileFromIntent_TrustedIntent_NoToken() {
        Intent intent = createIntent();
        IntentUtils.addTrustedIntentExtras(intent);
        assertFalse(ProfileTokenUtils.hasProfileToken(intent));

        AtomicReference<Profile> retrievedProfile = new AtomicReference<>(mProfile);
        ProfileTokenUtils.retrieveProfileFromIntent(intent, retrievedProfile::set);
        assertNull(retrievedProfile.get());
        verify(mProfileResolverNatives, never()).resolveProfileFromBytes(any(), any());
        verify(mProfileResolverNatives, never()).resolveProfile(any(), any());
    }

    @Test
    public void testRetrieveProfileFromIntent_InvalidProfile() {
        Intent intent = createIntent();
        ProfileTokenUtils.addProfileToIntent(mProfile, intent);

        AtomicReference<Profile> retrievedProfile = new AtomicReference<>(mProfile);
        ProfileTokenUtils.retrieveProfileFromIntent(intent, retrievedProfile::set);
        verify(mProfileResolverNatives)
                .resolveProfileFromBytes(aryEq(TOKEN_BYTES), mCallbackArgumentCaptor.capture());
        mCallbackArgumentCaptor.getValue().onResult(null);
        assertNull(retrievedProfile.get());
    }

    @Test
    public void testRetrieveProfileFromIntent_ValidProfile() {
        Intent intent = createIntent();
        ProfileTokenUtils.addProfileToIntent(mProfile, intent);

        AtomicReference<Profile> retrievedProfile = new AtomicReference<>();
        ProfileTokenUtils.retrieveProfileFromIntent(intent, retrievedProfile::set);
        // The encoded token is decoded back to the token bytes.
        verify(mProfileResolverNatives)
                .resolveProfileFromBytes(aryEq(TOKEN_BYTES), mCallbackArgumentCaptor.capture());
        mCallbackArgumentCaptor.getValue().onResult(mProfile);
        assertEquals(mProfile, retrievedProfile.get());
    }

    @Test
    public void testRetrieveProfileFromIntent_NonUtf8Bytes() {
        // Protobuf wire bytes are not generally valid UTF-8 (for example, varint lengths >= 128).
        String longBaseName = "a".repeat(128);
        when(mProfile.getBaseName()).thenReturn(longBaseName);
        byte[] nonUtf8Token =
                ProfileToken.newBuilder().setRelativePath(longBaseName).build().toByteArray();
        assertFalse(
                Arrays.equals(
                        nonUtf8Token,
                        new String(nonUtf8Token, StandardCharsets.UTF_8)
                                .getBytes(StandardCharsets.UTF_8)));

        Intent intent = createIntent();
        ProfileTokenUtils.addProfileToIntent(mProfile, intent);

        AtomicReference<Profile> retrievedProfile = new AtomicReference<>();
        ProfileTokenUtils.retrieveProfileFromIntent(intent, retrievedProfile::set);
        verify(mProfileResolverNatives)
                .resolveProfileFromBytes(aryEq(nonUtf8Token), mCallbackArgumentCaptor.capture());
        mCallbackArgumentCaptor.getValue().onResult(mProfile);
        assertEquals(mProfile, retrievedProfile.get());
    }

    @Test
    public void testRetrieveProfileFromIntent_LegacyToken() {
        Intent intent = createIntent();
        IntentUtils.addTrustedIntentExtras(intent);
        intent.putExtra(ProfileTokenUtils.Constants.LEGACY_PROFILE_TOKEN_EXTRA, LEGACY_TOKEN);

        AtomicReference<Profile> retrievedProfile = new AtomicReference<>();
        ProfileTokenUtils.retrieveProfileFromIntent(intent, retrievedProfile::set);
        verify(mProfileResolverNatives)
                .resolveProfile(eq(LEGACY_TOKEN), mCallbackArgumentCaptor.capture());
        mCallbackArgumentCaptor.getValue().onResult(mProfile);
        assertEquals(mProfile, retrievedProfile.get());
    }

    @Test
    public void testRetrieveProfileFromIntent_MalformedToken() {
        Intent intent = createIntent();
        IntentUtils.addTrustedIntentExtras(intent);
        intent.putExtra(ProfileTokenUtils.Constants.PROFILE_TOKEN_EXTRA, "not base64!");

        AtomicReference<Profile> retrievedProfile = new AtomicReference<>(mProfile);
        ProfileTokenUtils.retrieveProfileFromIntent(intent, retrievedProfile::set);
        assertNull(retrievedProfile.get());
        verify(mProfileResolverNatives, never()).resolveProfileFromBytes(any(), any());
    }

    @Test
    public void testAddProfileToIntent_ProfileScopedIdentity() {
        Intent intent = createIntent();
        ProfileTokenUtils.addProfileToIntent(mProfile, intent);
        Intent sameIntent = createIntent();
        ProfileTokenUtils.addProfileToIntent(mProfile, sameIntent);
        Intent otherProfileIntent = createIntent();
        ProfileTokenUtils.addProfileToIntent(mOtherProfile, otherProfileIntent);

        assertEquals(ENCODED_TOKEN, intent.getIdentifier());
        assertTrue(intent.filterEquals(sameIntent));
        assertFalse(intent.filterEquals(otherProfileIntent));
        assertFalse(intent.filterEquals(createIntent()));
    }

    @Test(expected = AssertionError.class)
    public void testAddProfileToIntent_ExistingIdentifierAsserts() {
        Intent intent = createIntent();
        intent.setIdentifier("custom_identifier");
        ProfileTokenUtils.addProfileToIntent(mProfile, intent);
    }

    @Test(expected = AssertionError.class)
    public void testAddProfileToIntent_CalledTwiceAsserts() {
        Intent intent = createIntent();
        ProfileTokenUtils.addProfileToIntent(mProfile, intent);
        ProfileTokenUtils.addProfileToIntent(mOtherProfile, intent);
    }

    @Test
    public void testAddProfileToIntent_PendingIntent() {
        Context context = ContextUtils.getApplicationContext();
        Intent intent = createIntent();
        ProfileTokenUtils.addProfileToIntent(mProfile, intent);
        Intent sameIntent = createIntent();
        ProfileTokenUtils.addProfileToIntent(mProfile, sameIntent);
        Intent otherProfileIntent = createIntent();
        ProfileTokenUtils.addProfileToIntent(mOtherProfile, otherProfileIntent);

        PendingIntent pendingIntent =
                PendingIntent.getActivity(context, /* requestCode= */ 0, intent, 0);
        PendingIntent samePendingIntent =
                PendingIntent.getActivity(context, /* requestCode= */ 0, sameIntent, 0);
        PendingIntent otherRequestCodePendingIntent =
                PendingIntent.getActivity(context, /* requestCode= */ 1, sameIntent, 0);
        PendingIntent otherProfilePendingIntent =
                PendingIntent.getActivity(context, /* requestCode= */ 0, otherProfileIntent, 0);

        assertEquals(pendingIntent, samePendingIntent);
        assertNotEquals(pendingIntent, otherRequestCodePendingIntent);
        assertNotEquals(pendingIntent, otherProfilePendingIntent);
    }

    @Test
    public void testGetNotificationTag() {
        assertEquals(
                "prefix:" + ENCODED_TOKEN,
                ProfileTokenUtils.getNotificationTag("prefix", mProfile));
        assertFalse(
                ProfileTokenUtils.getNotificationTag("prefix", mProfile)
                        .equals(ProfileTokenUtils.getNotificationTag("prefix", mOtherProfile)));
    }

    @Test
    public void testGetNotificationTagFromIntent() {
        Intent intent = createIntent();
        ProfileTokenUtils.addProfileToIntent(mProfile, intent);
        assertEquals(
                ProfileTokenUtils.getNotificationTag("prefix", mProfile),
                ProfileTokenUtils.getNotificationTagFromIntent("prefix", intent));
    }

    @Test
    public void testGetNotificationTagFromIntent_NoToken() {
        Intent untrustedIntent = createIntent();
        untrustedIntent.putExtra(ProfileTokenUtils.Constants.PROFILE_TOKEN_EXTRA, ENCODED_TOKEN);
        assertNull(ProfileTokenUtils.getNotificationTagFromIntent("prefix", untrustedIntent));

        Intent legacyIntent = createIntent();
        IntentUtils.addTrustedIntentExtras(legacyIntent);
        legacyIntent.putExtra(ProfileTokenUtils.Constants.LEGACY_PROFILE_TOKEN_EXTRA, LEGACY_TOKEN);
        assertNull(ProfileTokenUtils.getNotificationTagFromIntent("prefix", legacyIntent));
    }

    @Test
    public void testParseProfileToken_RegularProfile() {
        assertFalse(ProfileManager.isInitialized());

        ProfileToken parsed = ProfileTokenUtils.parseProfileToken(ENCODED_TOKEN);
        assertNotNull(parsed);
        assertEquals("Default", parsed.getRelativePath());
        assertEquals("", parsed.getOtrProfileId());
    }

    @Test
    public void testParseProfileToken_OtrProfiles() {
        assertFalse(ProfileManager.isInitialized());

        String primaryOtrId = OtrProfileId.serialize(OtrProfileId.getPrimaryOtrProfileId());
        String primaryOtrEncoded =
                encodeProto(
                        ProfileToken.newBuilder()
                                .setRelativePath("Default")
                                .setOtrProfileId(primaryOtrId)
                                .build());

        ProfileToken parsedPrimary = ProfileTokenUtils.parseProfileToken(primaryOtrEncoded);
        assertNotNull(parsedPrimary);
        assertEquals("Default", parsedPrimary.getRelativePath());
        assertEquals(primaryOtrId, parsedPrimary.getOtrProfileId());
        assertEquals(
                OtrProfileId.getPrimaryOtrProfileId(),
                OtrProfileId.deserializeWithoutVerify(parsedPrimary.getOtrProfileId()));

        OtrProfileId cctOtrId = new OtrProfileId("CCT:Incognito:1");
        String cctOtrSerialized = OtrProfileId.serialize(cctOtrId);
        String cctOtrEncoded =
                encodeProto(
                        ProfileToken.newBuilder()
                                .setRelativePath("Profile 1")
                                .setOtrProfileId(cctOtrSerialized)
                                .build());

        ProfileToken parsedCct = ProfileTokenUtils.parseProfileToken(cctOtrEncoded);
        assertNotNull(parsedCct);
        assertEquals("Profile 1", parsedCct.getRelativePath());
        assertEquals(cctOtrSerialized, parsedCct.getOtrProfileId());
        assertEquals(cctOtrId, OtrProfileId.deserializeWithoutVerify(parsedCct.getOtrProfileId()));
    }

    @Test
    public void testParseProfileToken_LongNonAsciiRelativePath() {
        assertFalse(ProfileManager.isInitialized());

        // Relative path >= 128 UTF-8 bytes produces a multi-byte protobuf varint (non-UTF-8).
        String longRelativePath = "é".repeat(70);
        OtrProfileId nonAsciiOtrId = new OtrProfileId("Test:\u00e9");
        when(mProfile.getBaseName()).thenReturn(longRelativePath);
        when(mProfile.getOtrProfileId()).thenReturn(nonAsciiOtrId);

        Intent intent = createIntent();
        ProfileTokenUtils.addProfileToIntent(mProfile, intent);
        String encodedToken =
                intent.getStringExtra(ProfileTokenUtils.Constants.PROFILE_TOKEN_EXTRA);

        ProfileToken parsed = ProfileTokenUtils.parseProfileToken(encodedToken);
        assertNotNull(parsed);
        assertEquals(longRelativePath, parsed.getRelativePath());
        assertEquals(OtrProfileId.serialize(nonAsciiOtrId), parsed.getOtrProfileId());
    }

    @Test
    public void testParseProfileToken_InvalidInputsReturnNull() {
        assertFalse(ProfileManager.isInitialized());

        String invalidWireTagEncoded = encodeBytes(new byte[] {0x00});
        String truncatedProtobufEncoded = encodeBytes(new byte[] {0x0a, 0x10});
        String defaultInstanceEncoded = encodeProto(ProfileToken.getDefaultInstance());
        String emptyRelativePathWithOtrEncoded =
                encodeProto(
                        ProfileToken.newBuilder()
                                .setOtrProfileId(
                                        OtrProfileId.serialize(
                                                OtrProfileId.getPrimaryOtrProfileId()))
                                .build());

        assertNull(ProfileTokenUtils.parseProfileToken(null));
        assertNull(ProfileTokenUtils.parseProfileToken(""));
        assertNull(ProfileTokenUtils.parseProfileToken("not base64!"));
        assertNull(ProfileTokenUtils.parseProfileToken(invalidWireTagEncoded));
        assertNull(ProfileTokenUtils.parseProfileToken(truncatedProtobufEncoded));
        assertNull(ProfileTokenUtils.parseProfileToken(defaultInstanceEncoded));
        assertNull(ProfileTokenUtils.parseProfileToken(emptyRelativePathWithOtrEncoded));
    }

    @Test
    public void testGetOriginalProfileBaseName_NullTokenReturnsNull() {
        assertFalse(ProfileManager.isInitialized());

        assertNull(ProfileTokenUtils.getOriginalProfileBaseName(null));
    }

    @Test
    public void testGetOriginalProfileBaseName_RegularTokenReturnsRelativePath() {
        assertFalse(ProfileManager.isInitialized());

        String encodedToken =
                encodeProto(ProfileToken.newBuilder().setRelativePath("Profile 2").build());
        assertEquals("Profile 2", ProfileTokenUtils.getOriginalProfileBaseName(encodedToken));
    }

    @Test
    public void testGetOriginalProfileBaseName_OtrTokenReturnsOriginalRelativePath() {
        assertFalse(ProfileManager.isInitialized());

        String primaryOtrId = OtrProfileId.serialize(OtrProfileId.getPrimaryOtrProfileId());
        String encodedToken =
                encodeProto(
                        ProfileToken.newBuilder()
                                .setRelativePath("Profile 2")
                                .setOtrProfileId(primaryOtrId)
                                .build());
        assertEquals("Profile 2", ProfileTokenUtils.getOriginalProfileBaseName(encodedToken));
    }

    @Test
    public void testGetOriginalProfileBaseName_InvalidTokenReturnsNull() {
        assertFalse(ProfileManager.isInitialized());

        String emptyRelativePathToken =
                encodeProto(ProfileToken.newBuilder().setRelativePath("").build());

        assertNull(ProfileTokenUtils.getOriginalProfileBaseName("not base64!"));
        assertNull(ProfileTokenUtils.getOriginalProfileBaseName(""));
        assertNull(ProfileTokenUtils.getOriginalProfileBaseName(emptyRelativePathToken));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_MULTIPROFILE)
    public void testMaybeAddOriginalProfileToIntent_RegularProfile() {
        Intent intent = createIntent();
        ProfileTokenUtils.maybeAddOriginalProfileToIntent(mProfile, intent);
        assertTrue(ProfileTokenUtils.hasProfileToken(intent));
        assertEquals(ENCODED_TOKEN, ProfileTokenUtils.getProfileToken(intent));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_MULTIPROFILE)
    public void testMaybeAddOriginalProfileToIntent_OtrProfile() {
        Intent intent = createIntent();
        ProfileTokenUtils.maybeAddOriginalProfileToIntent(mOtrProfile, intent);
        assertTrue(ProfileTokenUtils.hasProfileToken(intent));
        assertEquals(ENCODED_TOKEN, ProfileTokenUtils.getProfileToken(intent));
    }

    @Test
    @DisableFeatures(ChromeFeatureList.ANDROID_MULTIPROFILE)
    public void testMaybeAddOriginalProfileToIntent_FeatureDisabled() {
        Intent intent = createIntent();
        ProfileTokenUtils.maybeAddOriginalProfileToIntent(mProfile, intent);
        assertFalse(ProfileTokenUtils.hasProfileToken(intent));
        assertNull(ProfileTokenUtils.getProfileToken(intent));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_MULTIPROFILE)
    public void testMaybeAddOriginalProfileToIntent_ShuttingDownProfile() {
        when(mProfile.shutdownStarted()).thenReturn(true);
        Intent intent = createIntent();
        assertThrows(
                AssertionError.class,
                () -> ProfileTokenUtils.maybeAddOriginalProfileToIntent(mProfile, intent));
        assertFalse(ProfileTokenUtils.hasProfileToken(intent));
        verify(mProfile, never()).getOriginalProfile();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_MULTIPROFILE)
    public void testMaybeAddOriginalProfileToIntent_ShuttingDownOriginalProfile() {
        when(mProfile.shutdownStarted()).thenReturn(true);
        Intent intent = createIntent();
        assertThrows(
                AssertionError.class,
                () -> ProfileTokenUtils.maybeAddOriginalProfileToIntent(mOtrProfile, intent));
        assertFalse(ProfileTokenUtils.hasProfileToken(intent));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_MULTIPROFILE)
    public void testMaybeAddOriginalProfileToIntent_ExistingIdentifierAsserts() {
        Intent intent = createIntent();
        intent.setIdentifier("custom_identifier");
        assertThrows(
                AssertionError.class,
                () -> ProfileTokenUtils.maybeAddOriginalProfileToIntent(mProfile, intent));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_MULTIPROFILE)
    public void testMaybeAddOriginalProfileToIntentIfAbsent_AttachesWhenAbsent() {
        Intent intent = createIntent();
        ProfileTokenUtils.maybeAddOriginalProfileToIntentIfAbsent(mOtrProfile, intent);
        assertTrue(ProfileTokenUtils.hasProfileToken(intent));
        assertEquals(ENCODED_TOKEN, ProfileTokenUtils.getProfileToken(intent));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_MULTIPROFILE)
    public void testMaybeAddOriginalProfileToIntentIfAbsent_PreservesExistingToken() {
        Intent intent = createIntent();
        ProfileTokenUtils.addProfileToIntent(mOtherProfile, intent);

        ProfileTokenUtils.maybeAddOriginalProfileToIntentIfAbsent(mProfile, intent);
        assertTrue(ProfileTokenUtils.hasProfileToken(intent));
        assertEquals(OTHER_ENCODED_TOKEN, ProfileTokenUtils.getProfileToken(intent));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_MULTIPROFILE)
    public void testMaybeAddOriginalProfileToIntentIfAbsent_PreservesLegacyToken() {
        Intent intent = createIntent();
        IntentUtils.addTrustedIntentExtras(intent);
        intent.putExtra(ProfileTokenUtils.Constants.LEGACY_PROFILE_TOKEN_EXTRA, LEGACY_TOKEN);

        ProfileTokenUtils.maybeAddOriginalProfileToIntentIfAbsent(mOtherProfile, intent);

        assertTrue(ProfileTokenUtils.hasProfileToken(intent));
        assertNull(ProfileTokenUtils.getProfileToken(intent));
        assertTrue(intent.hasExtra(ProfileTokenUtils.Constants.LEGACY_PROFILE_TOKEN_EXTRA));
        assertEquals(
                LEGACY_TOKEN,
                IntentUtils.safeGetStringExtra(
                        intent, ProfileTokenUtils.Constants.LEGACY_PROFILE_TOKEN_EXTRA));
        assertFalse(intent.hasExtra(ProfileTokenUtils.Constants.PROFILE_TOKEN_EXTRA));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_MULTIPROFILE)
    public void testMaybeAddOriginalProfileToIntentIfAbsent_ExistingIdentifierAsserts() {
        Intent intent = createIntent();
        intent.setIdentifier("custom_identifier");

        assertThrows(
                AssertionError.class,
                () -> ProfileTokenUtils.maybeAddOriginalProfileToIntentIfAbsent(mProfile, intent));
        assertEquals("custom_identifier", intent.getIdentifier());
        assertFalse(ProfileTokenUtils.hasProfileToken(intent));
    }

    @Test
    @DisableFeatures(ChromeFeatureList.ANDROID_MULTIPROFILE)
    public void testMaybeAddOriginalProfileToIntentIfAbsent_FeatureDisabled() {
        Intent intent = createIntent();
        ProfileTokenUtils.maybeAddOriginalProfileToIntentIfAbsent(mProfile, intent);
        assertFalse(ProfileTokenUtils.hasProfileToken(intent));
        assertNull(ProfileTokenUtils.getProfileToken(intent));
    }

    @Test
    public void testCheckRegularProfileToken_Valid() {
        ProfileTokenUtils.checkRegularProfileToken(token("Default", ""));
        ProfileTokenUtils.checkRegularProfileToken(token("Profile 1", ""));
    }

    @Test
    public void testCheckRegularProfileToken_RejectsOffTheRecordToken() {
        ProfileToken token = token("Profile 1", "Incognito::1");
        IllegalArgumentException e =
                assertThrows(
                        IllegalArgumentException.class,
                        () -> ProfileTokenUtils.checkRegularProfileToken(token));
        assertTrue(e.getMessage().contains("requires a regular profile token"));
    }

    @Test
    public void testCheckRegularProfileToken_RejectsInvalidRelativePath() {
        ProfileToken emptyToken = token("", "");
        ProfileToken dotToken = token(".", "");
        ProfileToken dotDotToken = token("..", "");
        ProfileToken slashToken = token("a/b", "");
        ProfileToken absoluteToken = token("/data/Profile 1", "");

        assertThrows(
                IllegalArgumentException.class,
                () -> ProfileTokenUtils.checkRegularProfileToken(emptyToken));
        assertThrows(
                IllegalArgumentException.class,
                () -> ProfileTokenUtils.checkRegularProfileToken(dotToken));
        assertThrows(
                IllegalArgumentException.class,
                () -> ProfileTokenUtils.checkRegularProfileToken(dotDotToken));
        assertThrows(
                IllegalArgumentException.class,
                () -> ProfileTokenUtils.checkRegularProfileToken(slashToken));
        assertThrows(
                IllegalArgumentException.class,
                () -> ProfileTokenUtils.checkRegularProfileToken(absoluteToken));
    }

    @Test
    public void testTokenizeToBytes_RegularProfile() {
        assertArrayEquals(TOKEN_BYTES, ProfileTokenUtils.tokenizeToBytes(mProfile));
    }

    @Test
    public void testTokenizeToBytes_OtrProfile() {
        byte[] expected =
                new byte[] {
                    0x0a, 0x07, 'D', 'e', 'f', 'a', 'u', 'l', 't', 0x12, 0x22, 'O', 't', 'r', 'P',
                    'r', 'o', 'f', 'i', 'l', 'e', 'I', 'd', '{', 'p', 'r', 'o', 'f', 'i', 'l', 'e',
                    ':', ':', 'p', 'r', 'i', 'm', 'a', 'r', 'y', '_', 'o', 't', 'r', '}'
                };
        assertArrayEquals(expected, ProfileTokenUtils.tokenizeToBytes(mOtrProfile));
    }

    @Test
    public void testTokenizeToBytes_EmptyBaseName() {
        when(mProfile.getBaseName()).thenReturn("");
        assertArrayEquals(new byte[0], ProfileTokenUtils.tokenizeToBytes(mProfile));
    }

    private static ProfileToken token(String relativePath, String otrProfileId) {
        return ProfileToken.newBuilder()
                .setRelativePath(relativePath)
                .setOtrProfileId(otrProfileId)
                .build();
    }

    private static Intent createIntent() {
        Intent intent = new Intent();
        intent.setClass(ContextUtils.getApplicationContext(), TestActivity.class);
        return intent;
    }

    private static String encodeProto(ProfileToken proto) {
        return encodeBytes(proto.toByteArray());
    }

    private static String encodeBytes(byte[] bytes) {
        return Base64.getUrlEncoder().withoutPadding().encodeToString(bytes);
    }
}
