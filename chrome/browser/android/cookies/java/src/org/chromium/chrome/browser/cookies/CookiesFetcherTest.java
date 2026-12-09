// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.cookies;

import android.os.Bundle;

import org.junit.After;
import org.junit.Assert;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.Mockito;
import org.mockito.Spy;
import org.mockito.invocation.InvocationOnMock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.util.TempDirectory;

import org.chromium.base.ImportantFileWriterAndroid;
import org.chromium.base.ImportantFileWriterAndroidJni;
import org.chromium.base.ThreadUtils;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.RobolectricUtil;
import org.chromium.base.test.util.CallbackHelper;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileManager;
import org.chromium.chrome.browser.profiles.ProfileProvider;
import org.chromium.chrome.browser.session_crypto.SessionStateCryptor;

import java.io.File;
import java.io.FileOutputStream;
import java.io.PrintWriter;
import java.nio.file.Files;

/** Tests for CookiesFetcher. */
@RunWith(BaseRobolectricTestRunner.class)
public class CookiesFetcherTest {
    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private Profile mProfile1;
    @Mock private Profile mIncognitoProfile1;
    @Spy private ProfileProvider mProfileProvider;

    @Mock private CookiesFetcher.Natives mCookiesFetcherJni;
    @Mock private ImportantFileWriterAndroid.Natives mImportantFileWriterJni;

    private SessionStateCryptor mSessionStateCryptor;

    private CanonicalCookie mCookie0;
    private CanonicalCookie mCookie1;
    private CanonicalCookie mCookie2;

    @Before
    public void setUp() {
        Mockito.when(mProfile1.getOriginalProfile()).thenReturn(mProfile1);
        Mockito.when(mIncognitoProfile1.getOriginalProfile()).thenReturn(mProfile1);
        Mockito.when(mIncognitoProfile1.isPrimaryOtrProfile()).thenReturn(true);

        CookiesFetcherJni.setInstanceForTesting(mCookiesFetcherJni);

        TempDirectory tmpDir = new TempDirectory();
        String cookieFileDir = tmpDir.create("foo").toAbsolutePath().toString();
        Mockito.when(mCookiesFetcherJni.getCookieFileDirectory(Mockito.any()))
                .thenReturn(cookieFileDir);

        ImportantFileWriterAndroidJni.setInstanceForTesting(mImportantFileWriterJni);
        Mockito.when(
                        mImportantFileWriterJni.writeFileAtomically(
                                Mockito.anyString(), Mockito.any(byte[].class)))
                .thenAnswer(
                        (InvocationOnMock invocation) -> {
                            try (FileOutputStream stream =
                                    new FileOutputStream((String) invocation.getArgument(0))) {
                                stream.write(invocation.getArgument(1));
                                return true;
                            } catch (Exception ex) {
                                return false;
                            }
                        });

        mSessionStateCryptor = new SessionStateCryptor();

        mCookie0 =
                new CanonicalCookie(
                        "name",
                        "value",
                        "domain",
                        "path",
                        /* creation= */ 0,
                        /* expiration= */ 1,
                        /* lastAccess= */ 0,
                        /* lastUpdate= */ 0,
                        /* secure= */ false,
                        /* httpOnly= */ true,
                        /* sameSite= */ 0,
                        /* priority= */ 0,
                        /* partitionKey= */ "",
                        /* sourceScheme= */ 1,
                        /* sourcePort= */ 72,
                        /* sourceType= */ 0);
        mCookie1 =
                new CanonicalCookie(
                        "name2",
                        "value2",
                        ".domain2",
                        "path2",
                        /* creation= */ 10,
                        /* expiration= */ 20,
                        /* lastAccess= */ 15,
                        /* lastUpdate= */ 15,
                        /* secure= */ true,
                        /* httpOnly= */ false,
                        /* sameSite= */ 1,
                        /* priority= */ 1,
                        /* partitionKey= */ "",
                        /* sourceScheme= */ 2,
                        /* sourcePort= */ 445,
                        /* sourceType= */ 1);
        mCookie2 =
                new CanonicalCookie(
                        "name3",
                        "value3",
                        "domain3",
                        "path3",
                        /* creation= */ 10,
                        /* expiration= */ 20,
                        /* lastAccess= */ 15,
                        /* lastUpdate= */ 15,
                        /* secure= */ true,
                        /* httpOnly= */ false,
                        /* sameSite= */ 2,
                        /* priority= */ 2,
                        /* partitionKey= */ "https://toplevelsite.com",
                        /* sourceScheme= */ 2,
                        /* sourcePort= */ -1,
                        /* sourceType= */ 2);
    }

    @After
    public void tearDown() {
        // Each CookiesFetcher registers a static ProfileManager.Observer; clear them so they do
        // not leak across tests.
        ProfileManager.resetForTesting();
    }

    private void setupProfileProvider(Profile originalProfile, Profile incognitoProfile) {
        Mockito.when(mProfileProvider.getOriginalProfile()).thenReturn(originalProfile);
        Mockito.when(mProfileProvider.getOffTheRecordProfile(Mockito.anyBoolean()))
                .thenReturn(incognitoProfile);
    }

    private static String fetchLegacyFileName() {
        ThreadUtils.hasSubtleSideEffectsSetThreadAssertsDisabledForTesting(true);
        String fileName = CookiesFetcher.fetchLegacyFileName();
        ThreadUtils.hasSubtleSideEffectsSetThreadAssertsDisabledForTesting(false);
        return fileName;
    }

    private static String fetchAbsoluteFilePath(CookiesFetcher fetcher) {
        ThreadUtils.hasSubtleSideEffectsSetThreadAssertsDisabledForTesting(true);
        String fileName = fetcher.fetchAbsoluteFilePath();
        ThreadUtils.hasSubtleSideEffectsSetThreadAssertsDisabledForTesting(false);
        return fileName;
    }

    private void assertLegacyCookieFileExists(boolean exists) {
        String fileName = fetchLegacyFileName();

        File cookieFile = new File(fileName);
        Assert.assertEquals(exists, cookieFile.exists());
    }

    private void assertCookieFileExists(CookiesFetcher fetcher, boolean exists) {
        String fileName = fetchAbsoluteFilePath(fetcher);

        File cookieFile = new File(fileName);
        Assert.assertEquals(exists, cookieFile.exists());
    }

    @Test
    public void testRestoreCookies_NoOtrProfile_NoExistingFile() throws Exception {
        setupProfileProvider(mProfile1, null);
        CookiesFetcher fetcher = new CookiesFetcher(mProfileProvider, mSessionStateCryptor);

        assertCookieFileExists(fetcher, false);
        assertLegacyCookieFileExists(false);

        CallbackHelper restoreCallback = new CallbackHelper();
        fetcher.restoreCookies(restoreCallback::notifyCalled);
        RobolectricUtil.runAllBackgroundAndUi();
        restoreCallback.waitForOnly();

        assertCookieFileExists(fetcher, false);
        assertLegacyCookieFileExists(false);
    }

    @Test
    public void testRestoreCookies_NoOtrProfile_InitialProfile_LegacyExistingFile()
            throws Exception {
        setupProfileProvider(mProfile1, null);
        Mockito.when(mProfile1.isInitialProfile()).thenReturn(true);
        CookiesFetcher fetcher = new CookiesFetcher(mProfileProvider, mSessionStateCryptor);

        File cookieFile = new File(fetchLegacyFileName());
        try (PrintWriter writer = new PrintWriter(cookieFile)) {
            writer.println("Hey, I\"m a cookie!");
        }

        assertCookieFileExists(fetcher, false);
        assertLegacyCookieFileExists(true);

        CallbackHelper restoreCallback = new CallbackHelper();
        fetcher.restoreCookies(restoreCallback::notifyCalled);
        RobolectricUtil.runAllBackgroundAndUi();
        restoreCallback.waitForOnly();

        assertCookieFileExists(fetcher, false);
        assertLegacyCookieFileExists(false);
    }

    @Test
    public void testRestoreCookies_NoOtrProfile_InitialProfile_ExistingFile() throws Exception {
        setupProfileProvider(mProfile1, null);
        Mockito.when(mProfile1.isInitialProfile()).thenReturn(true);
        CookiesFetcher fetcher = new CookiesFetcher(mProfileProvider, mSessionStateCryptor);

        File cookieFile = new File(fetchAbsoluteFilePath(fetcher));
        try (PrintWriter writer = new PrintWriter(cookieFile)) {
            writer.println("Hey, I\"m a cookie!");
        }

        assertCookieFileExists(fetcher, true);
        assertLegacyCookieFileExists(false);

        CallbackHelper restoreCallback = new CallbackHelper();
        fetcher.restoreCookies(restoreCallback::notifyCalled);
        RobolectricUtil.runAllBackgroundAndUi();
        restoreCallback.waitForOnly();

        assertCookieFileExists(fetcher, false);
        assertLegacyCookieFileExists(false);
    }

    @Test
    public void testRestoreCookies_NoOtrProfile_NotInitialProfile_LegacyExistingFile()
            throws Exception {
        setupProfileProvider(mProfile1, null);
        Mockito.when(mProfile1.isInitialProfile()).thenReturn(false);
        CookiesFetcher fetcher = new CookiesFetcher(mProfileProvider, mSessionStateCryptor);

        File cookieFile = new File(fetchLegacyFileName());
        try (PrintWriter writer = new PrintWriter(cookieFile)) {
            writer.println("Hey, I\"m a cookie!");
        }

        assertLegacyCookieFileExists(true);
        CallbackHelper restoreCallback = new CallbackHelper();
        fetcher.restoreCookies(restoreCallback::notifyCalled);
        RobolectricUtil.runAllBackgroundAndUi();
        restoreCallback.waitForOnly();
        assertLegacyCookieFileExists(
                true); // Legacy file should not be deleted for non-initial profiles.
    }

    @Test
    public void testRestoreCookies_HasOtrProfile_NoExistingFile() throws Exception {
        setupProfileProvider(mProfile1, mIncognitoProfile1);
        CookiesFetcher fetcher = new CookiesFetcher(mProfileProvider, mSessionStateCryptor);
        assertLegacyCookieFileExists(false);
        CallbackHelper restoreCallback = new CallbackHelper();
        fetcher.restoreCookies(restoreCallback::notifyCalled);
        RobolectricUtil.runAllBackgroundAndUi();
        restoreCallback.waitForOnly();
        assertLegacyCookieFileExists(false);
    }

    @Test
    public void testPersistRestoreCookies() throws Exception {
        setupProfileProvider(mProfile1, mIncognitoProfile1);
        CookiesFetcher fetcher = new CookiesFetcher(mProfileProvider, mSessionStateCryptor);

        fetcher.persistCookies();
        Mockito.verify(mCookiesFetcherJni)
                .persistCookies(Mockito.eq(mIncognitoProfile1), Mockito.eq(fetcher));

        CanonicalCookie[] cookies = new CanonicalCookie[3];
        cookies[0] = mCookie0;
        cookies[1] = mCookie1;
        cookies[2] = mCookie2;
        fetcher.onCookieFetchFinished(cookies);
        RobolectricUtil.runAllBackgroundAndUi();

        assertLegacyCookieFileExists(false);
        assertCookieFileExists(fetcher, true);

        CallbackHelper restoreCallback = new CallbackHelper();
        fetcher.restoreCookies(restoreCallback::notifyCalled);
        RobolectricUtil.runAllBackgroundAndUi();
        restoreCallback.waitForOnly();

        Mockito.verify(mCookiesFetcherJni, Mockito.times(3))
                .restoreCookies(
                        Mockito.eq(mIncognitoProfile1),
                        Mockito.anyString(),
                        Mockito.anyString(),
                        Mockito.anyString(),
                        Mockito.anyString(),
                        Mockito.anyLong(),
                        Mockito.anyLong(),
                        Mockito.anyLong(),
                        Mockito.anyLong(),
                        Mockito.anyBoolean(),
                        Mockito.anyBoolean(),
                        Mockito.anyInt(),
                        Mockito.anyInt(),
                        Mockito.anyString(),
                        Mockito.anyInt(),
                        Mockito.anyInt(),
                        Mockito.anyInt());

        assertLegacyCookieFileExists(false);
        assertCookieFileExists(fetcher, false);
    }

    @Test
    public void testRestoreCookies_InitialProfile_LegacyFile() throws Exception {
        setupProfileProvider(mProfile1, mIncognitoProfile1);
        Mockito.when(mProfile1.isInitialProfile()).thenReturn(true);
        CookiesFetcher fetcher = new CookiesFetcher(mProfileProvider, mSessionStateCryptor);

        CanonicalCookie[] cookies = new CanonicalCookie[3];
        cookies[0] = mCookie0;
        cookies[1] = mCookie1;
        cookies[2] = mCookie2;
        CookiesFetcher.saveFetchedCookiesToDisk(
                fetchLegacyFileName(), mSessionStateCryptor, cookies);
        RobolectricUtil.runAllBackgroundAndUi();

        assertLegacyCookieFileExists(true);
        assertCookieFileExists(fetcher, false);

        CallbackHelper restoreCallback = new CallbackHelper();
        fetcher.restoreCookies(restoreCallback::notifyCalled);
        RobolectricUtil.runAllBackgroundAndUi();
        restoreCallback.waitForOnly();

        // The legacy file is not attempted to restore due to the cipher key being wiped out during
        // app upgrade.
        Mockito.verify(mCookiesFetcherJni, Mockito.never())
                .restoreCookies(
                        Mockito.eq(mIncognitoProfile1),
                        Mockito.anyString(),
                        Mockito.anyString(),
                        Mockito.anyString(),
                        Mockito.anyString(),
                        Mockito.anyLong(),
                        Mockito.anyLong(),
                        Mockito.anyLong(),
                        Mockito.anyLong(),
                        Mockito.anyBoolean(),
                        Mockito.anyBoolean(),
                        Mockito.anyInt(),
                        Mockito.anyInt(),
                        Mockito.anyString(),
                        Mockito.anyInt(),
                        Mockito.anyInt(),
                        Mockito.anyInt());

        assertLegacyCookieFileExists(false);
        assertCookieFileExists(fetcher, false);
    }

    @Test
    public void testRestoreCookies_NotInitialProfile_LegacyFile() throws Exception {
        setupProfileProvider(mProfile1, mIncognitoProfile1);
        Mockito.when(mProfile1.isInitialProfile()).thenReturn(false);
        CookiesFetcher fetcher = new CookiesFetcher(mProfileProvider, mSessionStateCryptor);

        CanonicalCookie[] cookies = new CanonicalCookie[3];
        cookies[0] = mCookie0;
        cookies[1] = mCookie1;
        cookies[2] = mCookie2;
        CookiesFetcher.saveFetchedCookiesToDisk(
                fetchLegacyFileName(), mSessionStateCryptor, cookies);
        RobolectricUtil.runAllBackgroundAndUi();

        assertLegacyCookieFileExists(true);
        assertCookieFileExists(fetcher, false);

        CallbackHelper restoreCallback = new CallbackHelper();
        fetcher.restoreCookies(restoreCallback::notifyCalled);
        RobolectricUtil.runAllBackgroundAndUi();
        restoreCallback.waitForOnly();

        Mockito.verify(mCookiesFetcherJni, Mockito.never())
                .restoreCookies(
                        Mockito.eq(mIncognitoProfile1),
                        Mockito.anyString(),
                        Mockito.anyString(),
                        Mockito.anyString(),
                        Mockito.anyString(),
                        Mockito.anyLong(),
                        Mockito.anyLong(),
                        Mockito.anyLong(),
                        Mockito.anyLong(),
                        Mockito.anyBoolean(),
                        Mockito.anyBoolean(),
                        Mockito.anyInt(),
                        Mockito.anyInt(),
                        Mockito.anyString(),
                        Mockito.anyInt(),
                        Mockito.anyInt(),
                        Mockito.anyInt());

        assertLegacyCookieFileExists(
                true); // Legacy file should not be deleted for non-initial profiles.
        assertCookieFileExists(fetcher, false);
    }

    @Test
    public void testPersistCookies_InitializesGcmKeyBeforeBackgroundTasksDrain() throws Exception {
        setupProfileProvider(mProfile1, mIncognitoProfile1);
        CookiesFetcher fetcher = new CookiesFetcher(mProfileProvider, mSessionStateCryptor);

        // Trigger async cookie persistence without running background tasks yet, simulating
        // Activity#onSaveInstanceState() running before native cookie fetch finishes.
        fetcher.persistCookies();
        Bundle savedBundle = new Bundle();
        mSessionStateCryptor.saveToBundle(savedBundle);

        SessionStateCryptor restoredSessionStateCryptor = new SessionStateCryptor();
        Assert.assertTrue(restoredSessionStateCryptor.restoreFromBundle(savedBundle));

        // Finish async persistence and verify the bundle-restored cryptor can decrypt the file.
        fetcher.onCookieFetchFinished(new CanonicalCookie[] {mCookie0, mCookie1});
        RobolectricUtil.runAllBackgroundAndUi();
        assertCookieFileExists(fetcher, true);

        CookiesFetcher restoredFetcher =
                new CookiesFetcher(mProfileProvider, restoredSessionStateCryptor);
        CallbackHelper restoreCallback = new CallbackHelper();
        restoredFetcher.restoreCookies(restoreCallback::notifyCalled);
        RobolectricUtil.runAllBackgroundAndUi();
        restoreCallback.waitForOnly();

        verifyCookiesRestoredCount(mIncognitoProfile1, 2);
        assertCookieFileExists(restoredFetcher, false);
    }

    @Test
    public void testRestoreCookies_CorruptedFileFailsClosed() throws Exception {
        setupProfileProvider(mProfile1, mIncognitoProfile1);
        CookiesFetcher fetcher = new CookiesFetcher(mProfileProvider, mSessionStateCryptor);

        fetcher.onCookieFetchFinished(new CanonicalCookie[] {mCookie0});
        RobolectricUtil.runAllBackgroundAndUi();
        assertCookieFileExists(fetcher, true);

        // Corrupt a byte in the middle of the payload to prove GCM rejects mid-payload tampering.
        File cookieFile = new File(fetchAbsoluteFilePath(fetcher));
        byte[] encrypted = Files.readAllBytes(cookieFile.toPath());
        encrypted[encrypted.length / 2] ^= 0x01;
        Files.write(cookieFile.toPath(), encrypted);

        CallbackHelper restoreCallback = new CallbackHelper();
        fetcher.restoreCookies(restoreCallback::notifyCalled);
        RobolectricUtil.runAllBackgroundAndUi();
        restoreCallback.waitForOnly();

        verifyCookiesRestoredCount(mIncognitoProfile1, 0);
        assertCookieFileExists(fetcher, false);
    }

    @Test
    public void testRestoreCookies_WrongKeyFailsClosed() throws Exception {
        setupProfileProvider(mProfile1, mIncognitoProfile1);
        CookiesFetcher writer = new CookiesFetcher(mProfileProvider, mSessionStateCryptor);

        writer.onCookieFetchFinished(new CanonicalCookie[] {mCookie0});
        RobolectricUtil.runAllBackgroundAndUi();
        assertCookieFileExists(writer, true);

        // Initialize a distinct GCM key on the reader cryptor to exercise GCM tag verification.
        SessionStateCryptor otherSessionStateCryptor = new SessionStateCryptor();
        otherSessionStateCryptor.ensureGcmKey();
        CookiesFetcher reader = new CookiesFetcher(mProfileProvider, otherSessionStateCryptor);
        CallbackHelper restoreCallback = new CallbackHelper();
        reader.restoreCookies(restoreCallback::notifyCalled);
        RobolectricUtil.runAllBackgroundAndUi();
        restoreCallback.waitForOnly();

        verifyCookiesRestoredCount(mIncognitoProfile1, 0);
        assertCookieFileExists(reader, false);
    }

    private void verifyCookiesRestoredCount(Profile profile, int expectedCount) {
        Mockito.verify(mCookiesFetcherJni, Mockito.times(expectedCount))
                .restoreCookies(
                        Mockito.eq(profile),
                        Mockito.anyString(),
                        Mockito.anyString(),
                        Mockito.anyString(),
                        Mockito.anyString(),
                        Mockito.anyLong(),
                        Mockito.anyLong(),
                        Mockito.anyLong(),
                        Mockito.anyLong(),
                        Mockito.anyBoolean(),
                        Mockito.anyBoolean(),
                        Mockito.anyInt(),
                        Mockito.anyInt(),
                        Mockito.anyString(),
                        Mockito.anyInt(),
                        Mockito.anyInt(),
                        Mockito.anyInt());
    }

    @Test
    public void testPersistCookies_OtrProfileShuttingDown_SkipsPersist() {
        setupProfileProvider(mProfile1, mIncognitoProfile1);
        Mockito.when(mIncognitoProfile1.shutdownStarted()).thenReturn(true);
        CookiesFetcher fetcher = new CookiesFetcher(mProfileProvider, mSessionStateCryptor);

        fetcher.persistCookies();

        Mockito.verify(mCookiesFetcherJni, Mockito.never())
                .persistCookies(Mockito.any(), Mockito.any());
    }

    @Test
    public void testOnCookieFetchFinished_OtrProfileShuttingDown_DoesNotWriteFile() {
        setupProfileProvider(mProfile1, mIncognitoProfile1);
        CookiesFetcher fetcher = new CookiesFetcher(mProfileProvider, mSessionStateCryptor);
        fetcher.persistCookies();

        // Simulate OTR profile starting shutdown before an in-flight async cookie fetch completes.
        Mockito.when(mIncognitoProfile1.shutdownStarted()).thenReturn(true);
        fetcher.onCookieFetchFinished(new CanonicalCookie[] {mCookie0});
        RobolectricUtil.runAllBackgroundAndUi();

        assertCookieFileExists(fetcher, false);
    }

    @Test
    public void testOnCookieFetchFinished_NoOtrProfile_DoesNotWriteFile() {
        setupProfileProvider(mProfile1, mIncognitoProfile1);
        CookiesFetcher fetcher = new CookiesFetcher(mProfileProvider, mSessionStateCryptor);
        fetcher.persistCookies();

        // Simulate the OTR profile being destroyed before an in-flight async cookie fetch
        // completes.
        setupProfileProvider(mProfile1, null);
        fetcher.onCookieFetchFinished(new CanonicalCookie[] {mCookie0});
        RobolectricUtil.runAllBackgroundAndUi();

        assertCookieFileExists(fetcher, false);
    }
}
