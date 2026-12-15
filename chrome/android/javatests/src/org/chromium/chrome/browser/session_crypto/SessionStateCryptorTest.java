// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.session_crypto;

import static org.junit.Assert.assertArrayEquals;
import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;

import android.os.Bundle;
import android.os.PersistableBundle;

import androidx.test.annotation.UiThreadTest;
import androidx.test.filters.MediumTest;
import androidx.test.filters.SmallTest;

import org.junit.Before;
import org.junit.Test;
import org.junit.runner.RunWith;

import org.chromium.base.test.BaseJUnit4ClassRunner;
import org.chromium.base.test.util.Batch;

import java.security.SecureRandom;
import java.util.Arrays;

/**
 * Functional tests for the {@link SessionStateCryptor}. Confirms that saving and restoring data
 * works, as well as that AES-256-GCM encryption and decryption work.
 *
 * <p>Tests that confirm that the class is thread-safe would require putting potentially flaky hooks
 * throughout the class to simulate artificial blockages.
 */
@RunWith(BaseJUnit4ClassRunner.class)
@Batch(Batch.UNIT_TESTS)
public class SessionStateCryptorTest {
    private static final byte[] INPUT_DATA = {1, 16, 84};

    private static byte[] getRandomBytes(int n) {
        byte[] ret = new byte[n];
        new SecureRandom().nextBytes(ret);
        return ret;
    }

    private SessionStateCryptor mSessionStateCryptor;

    @Before
    public void setUp() {
        mSessionStateCryptor = new SessionStateCryptor();
    }

    /** Test for setting and getting the tab state storage key. */
    @Test
    @MediumTest
    @UiThreadTest
    public void testTabStateStorageKeySetAndGet() {
        // Initially, the key should be null.
        assertNull(mSessionStateCryptor.getKeyForTabStateStorage());

        byte[] key = getRandomBytes(SessionStateCryptor.GCM_KEY_LENGTH);
        mSessionStateCryptor.setKeyForTabStateStorage(key);
        assertArrayEquals(key, mSessionStateCryptor.getKeyForTabStateStorage());

        // Attempting to set the key again should fail (assert in SessionStateCryptor).
        // This test case would cause a CHECK failure.
        // byte[] anotherKey = getRandomBytes(SessionStateCryptor.GCM_KEY_LENGTH);
        // mSessionStateCryptor.setKeyForTabStateStorage(anotherKey);
    }

    /** Tests saving and restoring the tab state storage key from a bundle. */
    @Test
    @MediumTest
    @UiThreadTest
    public void testTabStateStorageKeySaveAndRestore() {
        // Set a key initially.
        byte[] originalKey = getRandomBytes(SessionStateCryptor.GCM_KEY_LENGTH);
        byte[] expectedOriginalKey = originalKey.clone();
        mSessionStateCryptor.setKeyForTabStateStorage(originalKey);

        // Save to bundle.
        Bundle bundle = new Bundle();
        mSessionStateCryptor.saveToBundle(bundle);
        assertTrue(bundle.containsKey(SessionStateCryptor.BUNDLE_TAB_STATE_STORAGE_KEY));
        assertArrayEquals(
                originalKey, bundle.getByteArray(SessionStateCryptor.BUNDLE_TAB_STATE_STORAGE_KEY));

        // Create a new cryptor and restore from bundle.
        SessionStateCryptor newSessionStateCryptor = new SessionStateCryptor();
        newSessionStateCryptor.restoreFromBundle(bundle);
        assertArrayEquals(originalKey, newSessionStateCryptor.getKeyForTabStateStorage());

        // Attempt to restore with a different key when one already exists.
        byte[] differentKey = getRandomBytes(SessionStateCryptor.GCM_KEY_LENGTH);
        Bundle differentBundle = new Bundle();
        differentBundle.putByteArray(
                SessionStateCryptor.BUNDLE_TAB_STATE_STORAGE_KEY, differentKey);
        newSessionStateCryptor.restoreFromBundle(differentBundle);
        assertArrayEquals(originalKey, newSessionStateCryptor.getKeyForTabStateStorage());

        // Clearing the restored cryptor must not mutate the Bundle-held key bytes.
        newSessionStateCryptor.clearKeys();
        assertArrayEquals(
                expectedOriginalKey,
                bundle.getByteArray(SessionStateCryptor.BUNDLE_TAB_STATE_STORAGE_KEY));

        // Ensure GCM key and tab state storage key are independent.
        Bundle gcmBundle = new Bundle();
        gcmBundle.putByteArray(
                SessionStateCryptor.BUNDLE_KEY_GCM,
                getRandomBytes(SessionStateCryptor.GCM_KEY_LENGTH));
        gcmBundle.putByteArray(SessionStateCryptor.BUNDLE_TAB_STATE_STORAGE_KEY, differentKey);

        SessionStateCryptor anotherSessionStateCryptor = new SessionStateCryptor();
        assertTrue(anotherSessionStateCryptor.restoreFromBundle(gcmBundle));
        assertArrayEquals(differentKey, anotherSessionStateCryptor.getKeyForTabStateStorage());
        assertNotNull(anotherSessionStateCryptor.getGcmKey(false));
    }

    @Test
    @SmallTest
    @UiThreadTest
    public void testClearKeys_rotatesGcmAndTabStateStorageKeys() {
        byte[] oldCiphertext = mSessionStateCryptor.encrypt(INPUT_DATA);
        assertNotNull(oldCiphertext);
        byte[] oldStorageKey = getRandomBytes(SessionStateCryptor.GCM_KEY_LENGTH);
        byte[] expectedOldStorageKey = oldStorageKey.clone();
        mSessionStateCryptor.setKeyForTabStateStorage(oldStorageKey);
        byte[] returnedOldStorageKey = mSessionStateCryptor.getKeyForTabStateStorage();
        Bundle bundleBeforeClear = new Bundle();
        mSessionStateCryptor.saveToBundle(bundleBeforeClear);

        mSessionStateCryptor.clearKeys();

        assertNull(mSessionStateCryptor.getGcmKey(false));
        assertNull(mSessionStateCryptor.getKeyForTabStateStorage());
        assertNull(mSessionStateCryptor.decrypt(oldCiphertext));
        // Defensive copies on ingress and egress must survive clearKeys() zeroing.
        assertArrayEquals(expectedOldStorageKey, oldStorageKey);
        assertArrayEquals(expectedOldStorageKey, returnedOldStorageKey);
        assertArrayEquals(
                expectedOldStorageKey,
                bundleBeforeClear.getByteArray(SessionStateCryptor.BUNDLE_TAB_STATE_STORAGE_KEY));

        // Cleared cryptor must not persist any keys to a Bundle.
        Bundle clearedBundle = new Bundle();
        mSessionStateCryptor.saveToBundle(clearedBundle);
        assertFalse(clearedBundle.containsKey(SessionStateCryptor.BUNDLE_KEY_GCM));
        assertFalse(clearedBundle.containsKey(SessionStateCryptor.BUNDLE_TAB_STATE_STORAGE_KEY));

        // Subsequent session generates fresh keys and cannot decrypt prior session ciphertext.
        byte[] newCiphertext = mSessionStateCryptor.encrypt(INPUT_DATA);
        assertNotNull(newCiphertext);
        assertArrayEquals(INPUT_DATA, mSessionStateCryptor.decrypt(newCiphertext));
        assertNull(mSessionStateCryptor.decrypt(oldCiphertext));

        byte[] newStorageKey = getRandomBytes(SessionStateCryptor.GCM_KEY_LENGTH);
        mSessionStateCryptor.setKeyForTabStateStorage(newStorageKey);
        assertArrayEquals(newStorageKey, mSessionStateCryptor.getKeyForTabStateStorage());
    }

    @Test
    @SmallTest
    @UiThreadTest
    public void testClearKeys_rejectsStaleBundleRestore() {
        mSessionStateCryptor.ensureGcmKey();
        byte[] oldStorageKey = getRandomBytes(SessionStateCryptor.GCM_KEY_LENGTH);
        mSessionStateCryptor.setKeyForTabStateStorage(oldStorageKey);

        Bundle staleBundle = new Bundle();
        mSessionStateCryptor.saveToBundle(staleBundle);
        PersistableBundle stalePersistableBundle = new PersistableBundle();
        mSessionStateCryptor.saveToPersistableBundle(stalePersistableBundle);

        mSessionStateCryptor.clearKeys();

        // Stale pre-clear Bundles must not repopulate cleared key slots.
        assertFalse(mSessionStateCryptor.restoreFromBundle(staleBundle));
        assertNull(mSessionStateCryptor.getGcmKey(false));
        assertNull(mSessionStateCryptor.getKeyForTabStateStorage());
        assertFalse(mSessionStateCryptor.restoreFromPersistableBundle(stalePersistableBundle));
        assertNull(mSessionStateCryptor.getGcmKey(false));

        // Even after a subsequent session initializes only the GCM key, a stale Bundle must not
        // repopulate the still-empty tab state storage slot.
        byte[] newCiphertext = mSessionStateCryptor.encrypt(INPUT_DATA);
        assertNotNull(newCiphertext);
        assertFalse(mSessionStateCryptor.restoreFromBundle(staleBundle));
        assertArrayEquals(INPUT_DATA, mSessionStateCryptor.decrypt(newCiphertext));
        assertNull(mSessionStateCryptor.getKeyForTabStateStorage());

        // Bundles captured from the active post-clear session still match the live keys.
        byte[] newStorageKey = getRandomBytes(SessionStateCryptor.GCM_KEY_LENGTH);
        mSessionStateCryptor.setKeyForTabStateStorage(newStorageKey);
        Bundle activeBundle = new Bundle();
        mSessionStateCryptor.saveToBundle(activeBundle);
        PersistableBundle activePersistableBundle = new PersistableBundle();
        mSessionStateCryptor.saveToPersistableBundle(activePersistableBundle);
        assertTrue(mSessionStateCryptor.restoreFromBundle(activeBundle));
        assertTrue(mSessionStateCryptor.restoreFromPersistableBundle(activePersistableBundle));
        assertArrayEquals(INPUT_DATA, mSessionStateCryptor.decrypt(newCiphertext));
        assertArrayEquals(newStorageKey, mSessionStateCryptor.getKeyForTabStateStorage());
    }

    @Test
    @SmallTest
    @UiThreadTest
    public void testEnsureGcmKeyInitializesKeyBeforeEncrypt() {
        assertNull(mSessionStateCryptor.getGcmKey(false));

        mSessionStateCryptor.ensureGcmKey();
        assertNotNull(mSessionStateCryptor.getGcmKey(false));

        Bundle savedBundle = new Bundle();
        mSessionStateCryptor.saveToBundle(savedBundle);
        assertTrue(savedBundle.containsKey(SessionStateCryptor.BUNDLE_KEY_GCM));

        // Subsequent ensureGcmKey() and encrypt() calls must keep the same key.
        mSessionStateCryptor.ensureGcmKey();
        byte[] ciphertext = mSessionStateCryptor.encrypt(INPUT_DATA);
        assertNotNull(ciphertext);

        SessionStateCryptor restoredCryptor = new SessionStateCryptor();
        assertTrue(restoredCryptor.restoreFromBundle(savedBundle));
        assertArrayEquals(INPUT_DATA, restoredCryptor.decrypt(ciphertext));
    }

    @Test
    @SmallTest
    public void testGcmEncryptAndDecrypt() {
        byte[] ciphertext1 = mSessionStateCryptor.encrypt(INPUT_DATA);
        assertNotNull(ciphertext1);
        assertEquals(
                SessionStateCryptor.GCM_NONCE_LENGTH
                        + INPUT_DATA.length
                        + SessionStateCryptor.GCM_TAG_LENGTH_BYTES,
                ciphertext1.length);
        assertArrayEquals(INPUT_DATA, mSessionStateCryptor.decrypt(ciphertext1));

        // Repeated encryptions must use fresh random nonces.
        byte[] ciphertext2 = mSessionStateCryptor.encrypt(INPUT_DATA);
        assertNotNull(ciphertext2);
        assertFalse(Arrays.equals(ciphertext1, ciphertext2));
        assertArrayEquals(INPUT_DATA, mSessionStateCryptor.decrypt(ciphertext2));

        // Empty plaintext must also round-trip cleanly.
        byte[] emptyCiphertext = mSessionStateCryptor.encrypt(new byte[0]);
        assertNotNull(emptyCiphertext);
        assertEquals(
                SessionStateCryptor.GCM_NONCE_LENGTH + SessionStateCryptor.GCM_TAG_LENGTH_BYTES,
                emptyCiphertext.length);
        assertArrayEquals(new byte[0], mSessionStateCryptor.decrypt(emptyCiphertext));
    }

    @Test
    @SmallTest
    public void testGcmDecryptRejectsTamperedAndTruncated() {
        byte[] ciphertext = mSessionStateCryptor.encrypt(INPUT_DATA);
        assertNotNull(ciphertext);

        // Tamper with nonce, ciphertext body, and authentication tag.
        int[] tamperedIndices = {0, SessionStateCryptor.GCM_NONCE_LENGTH, ciphertext.length - 1};
        for (int index : tamperedIndices) {
            byte[] tampered = Arrays.copyOf(ciphertext, ciphertext.length);
            tampered[index] ^= 0x01;
            assertNull(mSessionStateCryptor.decrypt(tampered));
        }

        // Truncated payloads shorter than nonce + tag must fail closed.
        assertNull(mSessionStateCryptor.decrypt(new byte[0]));
        assertNull(
                mSessionStateCryptor.decrypt(
                        new byte
                                [SessionStateCryptor.GCM_NONCE_LENGTH
                                        + SessionStateCryptor.GCM_TAG_LENGTH_BYTES
                                        - 1]));
    }

    @Test
    @SmallTest
    public void testGcmDecryptWrongKeyAndUninitialized() {
        byte[] ciphertext = mSessionStateCryptor.encrypt(INPUT_DATA);
        assertNotNull(ciphertext);

        // Uninitialized cryptor must fail closed without lazily generating a key.
        SessionStateCryptor uninitializedCryptor = new SessionStateCryptor();
        assertNull(uninitializedCryptor.decrypt(ciphertext));
        assertNull(uninitializedCryptor.getGcmKey(false));

        // Different initialized cryptor must reject the ciphertext.
        SessionStateCryptor otherCryptor = new SessionStateCryptor();
        assertNotNull(otherCryptor.encrypt(INPUT_DATA));
        assertNull(otherCryptor.decrypt(ciphertext));
    }

    @Test
    @MediumTest
    @UiThreadTest
    public void testGcmSaveAndRestoreBundle() {
        // Nothing should get saved out before a GCM key exists.
        Bundle initialBundle = new Bundle();
        mSessionStateCryptor.saveToBundle(initialBundle);
        assertFalse(initialBundle.containsKey(SessionStateCryptor.BUNDLE_KEY_GCM));

        byte[] ciphertext = mSessionStateCryptor.encrypt(INPUT_DATA);
        assertNotNull(ciphertext);

        Bundle savedBundle = new Bundle();
        mSessionStateCryptor.saveToBundle(savedBundle);
        assertTrue(savedBundle.containsKey(SessionStateCryptor.BUNDLE_KEY_GCM));

        // Restoring the same key into the same cryptor succeeds.
        assertTrue(mSessionStateCryptor.restoreFromBundle(savedBundle));

        // Restoring into a fresh cryptor recovers the key and decrypts existing ciphertext.
        SessionStateCryptor restoredCryptor = new SessionStateCryptor();
        assertNull(restoredCryptor.getGcmKey(false));
        assertTrue(restoredCryptor.restoreFromBundle(savedBundle));
        assertNotNull(restoredCryptor.getGcmKey(false));
        assertArrayEquals(INPUT_DATA, restoredCryptor.decrypt(ciphertext));
    }

    @Test
    @MediumTest
    @UiThreadTest
    public void testGcmBundleRestoration_NullEmptyInvalidAndDifferent() {
        assertFalse(mSessionStateCryptor.restoreFromBundle(null));
        assertFalse(mSessionStateCryptor.restoreFromBundle(new Bundle()));
        assertNull(mSessionStateCryptor.getGcmKey(false));

        // Invalid GCM key length must be rejected.
        Bundle invalidBundle = new Bundle();
        invalidBundle.putByteArray(SessionStateCryptor.BUNDLE_KEY_GCM, getRandomBytes(16));
        assertFalse(mSessionStateCryptor.restoreFromBundle(invalidBundle));
        assertNull(mSessionStateCryptor.getGcmKey(false));

        // Restoring a different GCM key after one is in use must fail and keep the original key.
        byte[] ciphertext = mSessionStateCryptor.encrypt(INPUT_DATA);
        assertNotNull(ciphertext);
        Bundle differentGcmBundle = new Bundle();
        differentGcmBundle.putByteArray(
                SessionStateCryptor.BUNDLE_KEY_GCM,
                getRandomBytes(SessionStateCryptor.GCM_KEY_LENGTH));
        assertFalse(mSessionStateCryptor.restoreFromBundle(differentGcmBundle));
        assertArrayEquals(INPUT_DATA, mSessionStateCryptor.decrypt(ciphertext));
    }

    @Test
    @MediumTest
    public void testGcmSaveRestoreAndClearPersistableBundle() {
        assertFalse(mSessionStateCryptor.restoreFromPersistableBundle(null));
        assertFalse(mSessionStateCryptor.restoreFromPersistableBundle(new PersistableBundle()));

        PersistableBundle invalidBundle = new PersistableBundle();
        invalidBundle.putIntArray(
                SessionStateCryptor.PERSISTENT_BUNDLE_KEY_GCM,
                SessionStateCryptor.convertByteToIntArray(getRandomBytes(16)));
        assertFalse(mSessionStateCryptor.restoreFromPersistableBundle(invalidBundle));
        assertNull(mSessionStateCryptor.getGcmKey(false));

        PersistableBundle initialBundle = new PersistableBundle();
        mSessionStateCryptor.saveToPersistableBundle(initialBundle);
        assertFalse(initialBundle.containsKey(SessionStateCryptor.PERSISTENT_BUNDLE_KEY_GCM));

        byte[] ciphertext = mSessionStateCryptor.encrypt(INPUT_DATA);
        assertNotNull(ciphertext);

        PersistableBundle savedBundle = new PersistableBundle();
        mSessionStateCryptor.saveToPersistableBundle(savedBundle);
        assertTrue(savedBundle.containsKey(SessionStateCryptor.PERSISTENT_BUNDLE_KEY_GCM));
        assertTrue(mSessionStateCryptor.restoreFromPersistableBundle(savedBundle));

        SessionStateCryptor restoredCryptor = new SessionStateCryptor();
        assertNull(restoredCryptor.getGcmKey(false));
        assertTrue(restoredCryptor.restoreFromPersistableBundle(savedBundle));
        assertNotNull(restoredCryptor.getGcmKey(false));
        assertArrayEquals(INPUT_DATA, restoredCryptor.decrypt(ciphertext));

        // Different GCM key in PersistableBundle must fail and preserve the existing key.
        PersistableBundle differentBundle = new PersistableBundle();
        differentBundle.putIntArray(
                SessionStateCryptor.PERSISTENT_BUNDLE_KEY_GCM,
                SessionStateCryptor.convertByteToIntArray(
                        getRandomBytes(SessionStateCryptor.GCM_KEY_LENGTH)));
        assertFalse(restoredCryptor.restoreFromPersistableBundle(differentBundle));
        assertArrayEquals(INPUT_DATA, restoredCryptor.decrypt(ciphertext));

        // Clearing persistent state must remove the GCM key.
        mSessionStateCryptor.clearPersistentIncognitoState(savedBundle);
        assertFalse(savedBundle.containsKey(SessionStateCryptor.PERSISTENT_BUNDLE_KEY_GCM));
    }

    @Test
    @SmallTest
    public void testPersistBytesAsInts_multipleOf4() {
        byte[] bytes = new byte[] {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16};

        int[] intArray = SessionStateCryptor.convertByteToIntArray(bytes);
        assertArrayEquals(
                new int[] {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16}, intArray);
        assertArrayEquals(bytes, SessionStateCryptor.convertIntToByteArray(intArray));
    }

    @Test
    @SmallTest
    public void testPersistBytesAsInts_notMultipleOf4() {
        byte[] bytes = new byte[] {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14};

        int[] intArray = SessionStateCryptor.convertByteToIntArray(bytes);
        assertArrayEquals(new int[] {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14}, intArray);
        assertArrayEquals(bytes, SessionStateCryptor.convertIntToByteArray(intArray));
    }
}
