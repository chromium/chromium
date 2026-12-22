// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;

import android.content.ComponentName;
import android.content.Intent;
import android.os.BadParcelableException;
import android.os.Bundle;
import android.os.Parcel;

import org.junit.After;
import org.junit.Before;
import org.junit.Test;
import org.junit.runner.RunWith;

import org.chromium.base.ApkInfo;
import org.chromium.base.ResettersForTesting;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.build.BuildConfig;
import org.chromium.build.annotations.Nullable;

import java.util.ArrayList;
import java.util.Arrays;
import java.util.List;

/** Unit tests for {@link LaunchIntentMetadata}. */
@RunWith(BaseRobolectricTestRunner.class)
public class LaunchIntentMetadataUnitTest {
    private static final class ToggleThrowingIntent extends Intent {
        boolean mThrowOnPutExtra;
        boolean mThrowOnRemoveExtra;
        int mGetByteArrayExtraCalls;

        ToggleThrowingIntent() {
            super(Intent.ACTION_VIEW);
            setPackage(ApkInfo.getHostPackageName());
        }

        @Override
        public byte @Nullable [] getByteArrayExtra(String name) {
            mGetByteArrayExtraCalls++;
            return super.getByteArrayExtra(name);
        }

        @Override
        public Intent putExtra(String name, byte @Nullable [] value) {
            if (mThrowOnPutExtra) throw new BadParcelableException("corrupt bundle on putExtra");
            return super.putExtra(name, value);
        }

        @Override
        public void removeExtra(String name) {
            if (mThrowOnRemoveExtra) {
                throw new BadParcelableException("corrupt bundle on removeExtra");
            }
            super.removeExtra(name);
        }
    }

    @Before
    public void setUp() {
        LaunchIntentMetadata.clearForTesting();
    }

    @After
    public void tearDown() {
        LaunchIntentMetadata.clearForTesting();
    }

    @Test
    public void attachAndReadAllFields_survivesMultipleReadsCopyAndExtraArrayMutation() {
        Intent intent = createSelfIntent();
        LaunchIntentMetadata.attach(
                intent,
                new LaunchIntentMetadata.Builder()
                        .setCallingActivityPackage("com.google.android.googlequicksearchbox")
                        .setLaunchedFromPackage("com.example.identity")
                        .setActivityReferrer("android-app://com.example.referrer")
                        .setCctEarlyNav(true)
                        .setLaunchedViaChromeLauncherActivity(true)
                        .setStartedTabbedChromeTask(true)
                        .build());

        byte[] token = intent.getByteArrayExtra(LaunchIntentMetadata.EXTRA_LAUNCH_METADATA_TOKEN);
        assertNotNull(token);
        assertEquals(LaunchIntentMetadata.TOKEN_BYTE_LENGTH, token.length);
        byte[] originalToken = token.clone();
        Intent copy = new Intent(intent);

        for (Intent candidate : new Intent[] {intent, copy, intent}) {
            assertEquals(
                    "com.google.android.googlequicksearchbox",
                    LaunchIntentMetadata.getCallingActivityPackage(candidate));
            assertEquals(
                    "com.example.identity", LaunchIntentMetadata.getLaunchedFromPackage(candidate));
            assertEquals(
                    "android-app://com.example.referrer",
                    LaunchIntentMetadata.getActivityReferrer(candidate));
            assertTrue(LaunchIntentMetadata.isCctEarlyNav(candidate));
            assertTrue(LaunchIntentMetadata.isLaunchedViaChromeLauncherActivity(candidate));
            assertTrue(LaunchIntentMetadata.isStartedTabbedChromeTask(candidate));
        }

        // Mutating the Intent's byte[] extra must not corrupt the backing store's ByteBuffer key.
        token[0] ^= (byte) 0xFF;
        assertNull(LaunchIntentMetadata.getCallingActivityPackage(intent));
        Intent replay =
                createSelfIntent()
                        .putExtra(LaunchIntentMetadata.EXTRA_LAUNCH_METADATA_TOKEN, originalToken);
        assertEquals(
                "com.google.android.googlequicksearchbox",
                LaunchIntentMetadata.getCallingActivityPackage(replay));
    }

    @Test
    public void missingForgedWrongTypeWrongLengthAndNullIntents_failClosed() {
        // Empty-store lookups must short-circuit without touching Intent extras.
        ToggleThrowingIntent emptyStoreProbe = new ToggleThrowingIntent();
        assertAllFieldsEmpty(emptyStoreProbe);
        assertEquals(0, emptyStoreProbe.mGetByteArrayExtraCalls);

        // Seed one entry so lookups exercise token extraction and validation paths.
        LaunchIntentMetadata.attach(createSelfIntent(), withCaller("com.example.live"));
        assertAllFieldsEmpty(emptyStoreProbe);
        assertEquals(6, emptyStoreProbe.mGetByteArrayExtraCalls);
        Intent[] invalidIntents = {
            null,
            new Intent(Intent.ACTION_VIEW),
            new Intent(Intent.ACTION_VIEW)
                    .putExtra(LaunchIntentMetadata.EXTRA_LAUNCH_METADATA_TOKEN, makeBytes(0x42)),
            new Intent(Intent.ACTION_VIEW)
                    .putExtra(LaunchIntentMetadata.EXTRA_LAUNCH_METADATA_TOKEN, new byte[16]),
            new Intent(Intent.ACTION_VIEW)
                    .putExtra(LaunchIntentMetadata.EXTRA_LAUNCH_METADATA_TOKEN, "forged-token"),
            new Intent(Intent.ACTION_VIEW)
                    .putExtra(LaunchIntentMetadata.EXTRA_LAUNCH_METADATA_TOKEN, 42),
        };
        for (Intent intent : invalidIntents) {
            assertAllFieldsEmpty(intent);
        }
    }

    @Test
    public void attachEmptyAndOverwrite_preserveSiblingsAndAvoidEmptyEviction() {
        List<Intent> existing = fillStoreToCapacity();
        Intent target = existing.get(LaunchIntentMetadata.MAX_ENTRIES - 1);
        Intent emptySibling = new Intent(target);

        LaunchIntentMetadata.attach(target, new LaunchIntentMetadata.Builder().build());
        assertFalse(target.hasExtra(LaunchIntentMetadata.EXTRA_LAUNCH_METADATA_TOKEN));
        assertAllFieldsEmpty(target);
        assertEquals(
                "com.example.app" + (LaunchIntentMetadata.MAX_ENTRIES - 1),
                LaunchIntentMetadata.getCallingActivityPackage(emptySibling));
        assertEquals(
                "com.example.app0",
                LaunchIntentMetadata.getCallingActivityPackage(existing.get(0)));

        Intent overwrite = createSelfIntent();
        LaunchIntentMetadata.attach(overwrite, withCaller("com.example.first"));
        byte[] firstToken =
                overwrite
                        .getByteArrayExtra(LaunchIntentMetadata.EXTRA_LAUNCH_METADATA_TOKEN)
                        .clone();
        Intent firstSibling = new Intent(overwrite);

        LaunchIntentMetadata.attach(overwrite, withCaller("com.example.second"));
        byte[] secondToken =
                overwrite.getByteArrayExtra(LaunchIntentMetadata.EXTRA_LAUNCH_METADATA_TOKEN);
        assertNotNull(secondToken);
        assertFalse(Arrays.equals(firstToken, secondToken));
        assertEquals(
                "com.example.second", LaunchIntentMetadata.getCallingActivityPackage(overwrite));
        assertEquals(
                "com.example.first", LaunchIntentMetadata.getCallingActivityPackage(firstSibling));
    }

    @Test
    public void attachAndMarkCctEarlyNav_refuseNonSelfIntentsAndStripPreExistingToken() {
        List<Intent> existing = fillStoreToCapacity();
        String selfPkg = ApkInfo.getHostPackageName();
        Intent withSelector =
                new Intent(Intent.ACTION_VIEW)
                        .setComponent(new ComponentName(selfPkg, "org.chromium.FakeActivity"));
        withSelector.setSelector(new Intent(Intent.ACTION_VIEW).setPackage("com.example.other"));

        Intent[] nonSelfIntents = {
            new Intent(Intent.ACTION_VIEW),
            new Intent(Intent.ACTION_VIEW).setPackage("com.example.other"),
            new Intent(Intent.ACTION_VIEW)
                    .setComponent(new ComponentName(selfPkg, "org.chromium.FakeActivity"))
                    .setPackage("com.example.other"),
            new Intent(Intent.ACTION_VIEW)
                    .setComponent(
                            new ComponentName("com.example.other", "com.example.OtherActivity"))
                    .setPackage(selfPkg),
            withSelector,
        };
        for (int i = 0; i < nonSelfIntents.length; i++) {
            Intent nonSelf = nonSelfIntents[i];
            LaunchIntentMetadata badMetadata = withCaller("com.example.bad" + i);
            nonSelf.putExtra(LaunchIntentMetadata.EXTRA_LAUNCH_METADATA_TOKEN, makeBytes(0x10 + i));
            runExpectingAssertIfEnabled(() -> LaunchIntentMetadata.attach(nonSelf, badMetadata));
            assertFalse(nonSelf.hasExtra(LaunchIntentMetadata.EXTRA_LAUNCH_METADATA_TOKEN));
            assertAllFieldsEmpty(nonSelf);
        }

        Intent liveSelf = existing.get(LaunchIntentMetadata.MAX_ENTRIES - 1);
        Intent[] nonSelfEarlyNavCopies = {
            new Intent(liveSelf).setPackage("com.example.other"),
            new Intent(liveSelf)
                    .setComponent(
                            new ComponentName("com.example.other", "com.example.OtherActivity"))
                    .setPackage(selfPkg),
        };
        for (Intent nonSelfCopy : nonSelfEarlyNavCopies) {
            runExpectingAssertIfEnabled(() -> LaunchIntentMetadata.markCctEarlyNav(nonSelfCopy));
            assertFalse(nonSelfCopy.hasExtra(LaunchIntentMetadata.EXTRA_LAUNCH_METADATA_TOKEN));
        }
        assertFalse(LaunchIntentMetadata.isCctEarlyNav(liveSelf));
        assertEquals(
                "com.example.app0",
                LaunchIntentMetadata.getCallingActivityPackage(existing.get(0)));
    }

    @Test
    public void attachAndMarkCctEarlyNav_throwingPutExtra_stripsPriorTokenWithoutEvicting() {
        List<Intent> existing = new ArrayList<>();
        for (int i = 0; i < LaunchIntentMetadata.MAX_ENTRIES - 1; i++) {
            Intent intent = createSelfIntent();
            LaunchIntentMetadata.attach(intent, withCaller("com.example.app" + i));
            existing.add(intent);
        }

        ToggleThrowingIntent badAttach = new ToggleThrowingIntent();
        LaunchIntentMetadata.attach(badAttach, withCaller("com.example.prior"));
        Intent siblingCopy = new Intent(badAttach);
        badAttach.mThrowOnPutExtra = true;
        LaunchIntentMetadata.attach(badAttach, withCaller("com.example.bad"));
        assertFalse(badAttach.hasExtra(LaunchIntentMetadata.EXTRA_LAUNCH_METADATA_TOKEN));
        assertAllFieldsEmpty(badAttach);
        assertEquals(
                "com.example.prior", LaunchIntentMetadata.getCallingActivityPackage(siblingCopy));

        ToggleThrowingIntent badEarlyNav = new ToggleThrowingIntent();
        badEarlyNav.putExtra(LaunchIntentMetadata.EXTRA_LAUNCH_METADATA_TOKEN, makeBytes(0x55));
        badEarlyNav.mThrowOnPutExtra = true;
        LaunchIntentMetadata.markCctEarlyNav(badEarlyNav);
        assertFalse(badEarlyNav.hasExtra(LaunchIntentMetadata.EXTRA_LAUNCH_METADATA_TOKEN));
        assertAllFieldsEmpty(badEarlyNav);
        assertEquals(
                "com.example.app0",
                LaunchIntentMetadata.getCallingActivityPackage(existing.get(0)));
    }

    @Test
    public void stripTokenIntent_throwingRemoveExtra_clearsCorruptExtrasAndPreservesAttach() {
        ToggleThrowingIntent corruptForStrip = new ToggleThrowingIntent();
        corruptForStrip.putExtra(LaunchIntentMetadata.EXTRA_LAUNCH_METADATA_TOKEN, makeBytes(0x66));
        corruptForStrip.putExtra("other_extra", "keep_me");
        corruptForStrip.mThrowOnRemoveExtra = true;

        LaunchIntentMetadata.stripToken(corruptForStrip);
        assertFalse(corruptForStrip.hasExtra(LaunchIntentMetadata.EXTRA_LAUNCH_METADATA_TOKEN));
        assertFalse(corruptForStrip.hasExtra("other_extra"));

        ToggleThrowingIntent corruptForAttach = new ToggleThrowingIntent();
        corruptForAttach.putExtra(
                LaunchIntentMetadata.EXTRA_LAUNCH_METADATA_TOKEN, makeBytes(0x77));
        corruptForAttach.putExtra("other_extra", "drop_me");
        corruptForAttach.mThrowOnRemoveExtra = true;
        LaunchIntentMetadata.attach(corruptForAttach, withCaller("com.example.verified"));
        assertFalse(corruptForAttach.hasExtra("other_extra"));
        assertEquals(
                "com.example.verified",
                LaunchIntentMetadata.getCallingActivityPackage(corruptForAttach));

        List<Intent> existing = fillStoreToCapacity();
        ToggleThrowingIntent totallyBroken = new ToggleThrowingIntent();
        totallyBroken.putExtra(LaunchIntentMetadata.EXTRA_LAUNCH_METADATA_TOKEN, makeBytes(0x88));
        totallyBroken.putExtra("other_extra", "drop_me");
        totallyBroken.mThrowOnRemoveExtra = true;
        totallyBroken.mThrowOnPutExtra = true;
        LaunchIntentMetadata.attach(totallyBroken, withCaller("com.example.broken"));
        assertFalse(totallyBroken.hasExtra(LaunchIntentMetadata.EXTRA_LAUNCH_METADATA_TOKEN));
        assertFalse(totallyBroken.hasExtra("other_extra"));
        assertAllFieldsEmpty(totallyBroken);
        assertEquals(
                "com.example.app0",
                LaunchIntentMetadata.getCallingActivityPackage(existing.get(0)));
    }

    @Test
    public void stripTokenBundle_stripsTokenAndClearsPartiallyUnparcelledCorruptBundle() {
        assertTrue(LaunchIntentMetadata.stripToken((Bundle) null));

        Intent intent = createSelfIntent().putExtra("unrelated_extra", "preserved");
        LaunchIntentMetadata.attach(intent, withCaller("com.example.app"));

        Bundle copiedExtras = new Bundle(intent.getExtras());
        assertTrue(LaunchIntentMetadata.stripToken(copiedExtras));
        assertFalse(copiedExtras.containsKey(LaunchIntentMetadata.EXTRA_LAUNCH_METADATA_TOKEN));
        assertEquals("preserved", copiedExtras.getString("unrelated_extra"));
        assertEquals("com.example.app", LaunchIntentMetadata.getCallingActivityPackage(intent));

        byte[] liveToken =
                intent.getByteArrayExtra(LaunchIntentMetadata.EXTRA_LAUNCH_METADATA_TOKEN);
        assertNotNull(liveToken);
        Bundle corruptBundle = createCorruptParcelledBundleWithToken(liveToken);
        assertFalse(LaunchIntentMetadata.stripToken(corruptBundle));
        assertFalse(corruptBundle.containsKey(LaunchIntentMetadata.EXTRA_LAUNCH_METADATA_TOKEN));
        assertEquals("com.example.app", LaunchIntentMetadata.getCallingActivityPackage(intent));
    }

    @Test
    public void putForTesting_allowsBareIntentAndRegistersPerTokenResetter() {
        Intent liveIntent = createSelfIntent();
        LaunchIntentMetadata.attach(liveIntent, withCaller("com.example.live"));

        Intent testIntent = new Intent(Intent.ACTION_VIEW);
        LaunchIntentMetadata.putForTesting(testIntent, withCaller("com.example.test"));
        assertEquals(
                "com.example.live", LaunchIntentMetadata.getCallingActivityPackage(liveIntent));
        assertEquals(
                "com.example.test", LaunchIntentMetadata.getCallingActivityPackage(testIntent));

        // Flushes all method-scoped resetters registered earlier in this test.
        try {
            ResettersForTesting.afterHooksDidExecute();
        } finally {
            ResettersForTesting.beforeHooksWillExecute();
        }
        assertNull(LaunchIntentMetadata.getCallingActivityPackage(testIntent));
        assertEquals(
                "com.example.live", LaunchIntentMetadata.getCallingActivityPackage(liveIntent));
    }

    @Test
    public void stripTokenAndRemove_invalidateLookup() {
        Intent intent = createSelfIntent();
        LaunchIntentMetadata.attach(intent, withCaller("com.example.app"));
        Intent copy1 = new Intent(intent);
        Intent copy2 = new Intent(intent);

        LaunchIntentMetadata.stripToken((Intent) null);
        LaunchIntentMetadata.stripToken(intent);
        assertFalse(intent.hasExtra(LaunchIntentMetadata.EXTRA_LAUNCH_METADATA_TOKEN));
        assertNull(LaunchIntentMetadata.getCallingActivityPackage(intent));
        assertEquals("com.example.app", LaunchIntentMetadata.getCallingActivityPackage(copy1));

        LaunchIntentMetadata.remove(copy1);
        assertFalse(copy1.hasExtra(LaunchIntentMetadata.EXTRA_LAUNCH_METADATA_TOKEN));
        assertNull(LaunchIntentMetadata.getCallingActivityPackage(copy1));
        assertTrue(copy2.hasExtra(LaunchIntentMetadata.EXTRA_LAUNCH_METADATA_TOKEN));
        assertNull(LaunchIntentMetadata.getCallingActivityPackage(copy2));
    }

    @Test
    public void markCctEarlyNav_freshLiveAndForgedTokenBehavior() {
        // Fresh intent attaches a new token and sets only cctEarlyNav.
        Intent fresh = createSelfIntent();
        LaunchIntentMetadata.markCctEarlyNav(fresh);
        byte[] freshToken =
                fresh.getByteArrayExtra(LaunchIntentMetadata.EXTRA_LAUNCH_METADATA_TOKEN);
        assertNotNull(freshToken);
        assertEquals(LaunchIntentMetadata.TOKEN_BYTE_LENGTH, freshToken.length);
        assertTrue(LaunchIntentMetadata.isCctEarlyNav(fresh));
        assertNull(LaunchIntentMetadata.getCallingActivityPackage(fresh));
        assertFalse(LaunchIntentMetadata.isLaunchedViaChromeLauncherActivity(fresh));

        // Live token updates in place, preserving all other fields across sibling copies.
        Intent live = createSelfIntent();
        LaunchIntentMetadata.attach(
                live,
                new LaunchIntentMetadata.Builder()
                        .setCallingActivityPackage("com.example.caller")
                        .setLaunchedFromPackage("com.example.identity")
                        .setActivityReferrer("android-app://com.example.referrer")
                        .setLaunchedViaChromeLauncherActivity(true)
                        .setStartedTabbedChromeTask(true)
                        .build());
        Intent copy = new Intent(live);
        LaunchIntentMetadata.markCctEarlyNav(live);
        for (Intent candidate : new Intent[] {live, copy}) {
            assertTrue(LaunchIntentMetadata.isCctEarlyNav(candidate));
            assertEquals(
                    "com.example.caller",
                    LaunchIntentMetadata.getCallingActivityPackage(candidate));
            assertEquals(
                    "com.example.identity", LaunchIntentMetadata.getLaunchedFromPackage(candidate));
            assertEquals(
                    "android-app://com.example.referrer",
                    LaunchIntentMetadata.getActivityReferrer(candidate));
            assertTrue(LaunchIntentMetadata.isLaunchedViaChromeLauncherActivity(candidate));
            assertTrue(LaunchIntentMetadata.isStartedTabbedChromeTask(candidate));
        }

        // Unrecognized/forged token is replaced; attacker's chosen token stays unmapped.
        byte[] attackerToken = makeBytes(0xAB);
        Intent forged =
                createSelfIntent()
                        .putExtra(LaunchIntentMetadata.EXTRA_LAUNCH_METADATA_TOKEN, attackerToken);
        LaunchIntentMetadata.markCctEarlyNav(forged);
        byte[] assigned =
                forged.getByteArrayExtra(LaunchIntentMetadata.EXTRA_LAUNCH_METADATA_TOKEN);
        assertNotNull(assigned);
        assertFalse(Arrays.equals(attackerToken, assigned));
        assertTrue(LaunchIntentMetadata.isCctEarlyNav(forged));
        Intent replay =
                createSelfIntent()
                        .putExtra(LaunchIntentMetadata.EXTRA_LAUNCH_METADATA_TOKEN, attackerToken);
        assertFalse(LaunchIntentMetadata.isCctEarlyNav(replay));
    }

    @Test
    public void lruEviction_boundsStoreSizeAndPreservesRecentlyAccessedEntry() {
        List<Intent> intents = fillStoreToCapacity();
        assertEquals(
                "com.example.app0", LaunchIntentMetadata.getCallingActivityPackage(intents.get(0)));

        Intent overflow = createSelfIntent();
        LaunchIntentMetadata.attach(overflow, withCaller("com.example.overflow"));
        assertEquals(
                "com.example.app0", LaunchIntentMetadata.getCallingActivityPackage(intents.get(0)));
        assertNull(LaunchIntentMetadata.getCallingActivityPackage(intents.get(1)));
        assertEquals(
                "com.example.overflow", LaunchIntentMetadata.getCallingActivityPackage(overflow));
    }

    private static Intent createSelfIntent() {
        return new Intent(Intent.ACTION_VIEW).setPackage(ApkInfo.getHostPackageName());
    }

    private static LaunchIntentMetadata withCaller(String pkg) {
        return new LaunchIntentMetadata.Builder().setCallingActivityPackage(pkg).build();
    }

    private static byte[] makeBytes(int fill) {
        byte[] bytes = new byte[LaunchIntentMetadata.TOKEN_BYTE_LENGTH];
        Arrays.fill(bytes, (byte) fill);
        return bytes;
    }

    private static List<Intent> fillStoreToCapacity() {
        List<Intent> intents = new ArrayList<>();
        for (int i = 0; i < LaunchIntentMetadata.MAX_ENTRIES; i++) {
            Intent intent = createSelfIntent();
            LaunchIntentMetadata.attach(intent, withCaller("com.example.app" + i));
            intents.add(intent);
        }
        return intents;
    }

    private static Bundle createCorruptParcelledBundleWithToken(byte[] token) {
        Parcel inner = Parcel.obtain();
        Parcel outer = Parcel.obtain();
        try {
            // Write a valid token followed by an invalid Parcel value type so unparcelling
            // populates the token before throwing RuntimeException / BadParcelableException.
            inner.writeInt(2);
            inner.writeString(LaunchIntentMetadata.EXTRA_LAUNCH_METADATA_TOKEN);
            inner.writeInt(13); // Parcel.VAL_BYTEARRAY
            inner.writeByteArray(token);
            inner.writeString("bad_entry");
            inner.writeInt(99999);

            outer.writeInt(inner.dataSize());
            outer.writeInt(0x4C444E42); // BaseBundle.BUNDLE_MAGIC ('BNDL')
            outer.appendFrom(inner, 0, inner.dataSize());
            outer.setDataPosition(0);

            Bundle bundle = outer.readBundle(LaunchIntentMetadataUnitTest.class.getClassLoader());
            assertNotNull(bundle);
            return bundle;
        } finally {
            inner.recycle();
            outer.recycle();
        }
    }

    private static void runExpectingAssertIfEnabled(Runnable action) {
        AssertionError caught = null;
        try {
            action.run();
        } catch (AssertionError e) {
            caught = e;
        }
        assertEquals(BuildConfig.ENABLE_ASSERTS, caught != null);
        if (caught != null) {
            assertEquals(
                    "LaunchIntentMetadata may only be attached to intents targeting self.",
                    caught.getMessage());
        }
    }

    private static void assertAllFieldsEmpty(@Nullable Intent intent) {
        assertNull(LaunchIntentMetadata.getCallingActivityPackage(intent));
        assertNull(LaunchIntentMetadata.getLaunchedFromPackage(intent));
        assertNull(LaunchIntentMetadata.getActivityReferrer(intent));
        assertFalse(LaunchIntentMetadata.isCctEarlyNav(intent));
        assertFalse(LaunchIntentMetadata.isLaunchedViaChromeLauncherActivity(intent));
        assertFalse(LaunchIntentMetadata.isStartedTabbedChromeTask(intent));
    }
}
