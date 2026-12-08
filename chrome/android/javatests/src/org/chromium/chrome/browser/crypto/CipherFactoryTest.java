// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.crypto;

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
 * Functional tests for the {@link CipherFactory}. Confirms that saving and restoring data works, as
 * well as that AES-256-GCM encryption and decryption work.
 *
 * <p>Tests that confirm that the class is thread-safe would require putting potentially flaky hooks
 * throughout the class to simulate artificial blockages.
 */
@RunWith(BaseJUnit4ClassRunner.class)
@Batch(Batch.UNIT_TESTS)
public class CipherFactoryTest {
    private static final byte[] INPUT_DATA = {1, 16, 84};

    private static byte[] getRandomBytes(int n) {
        byte[] ret = new byte[n];
        new SecureRandom().nextBytes(ret);
        return ret;
    }

    private CipherFactory mCipherFactory;

    @Before
    public void setUp() {
        mCipherFactory = new CipherFactory();
    }

    /** Test for setting and getting the tab state storage key. */
    @Test
    @MediumTest
    @UiThreadTest
    public void testTabStateStorageKeySetAndGet() {
        // Initially, the key should be null.
        assertNull(mCipherFactory.getKeyForTabStateStorage());

        byte[] key = getRandomBytes(CipherFactory.GCM_KEY_LENGTH);
        mCipherFactory.setKeyForTabStateStorage(key);
        assertArrayEquals(key, mCipherFactory.getKeyForTabStateStorage());

        // Attempting to set the key again should fail (assert in CipherFactory).
        // This test case would cause a CHECK failure.
        // byte[] anotherKey = getRandomBytes(CipherFactory.GCM_KEY_LENGTH);
        // mCipherFactory.setKeyForTabStateStorage(anotherKey);
    }

    /** Tests saving and restoring the tab state storage key from a bundle. */
    @Test
    @MediumTest
    @UiThreadTest
    public void testTabStateStorageKeySaveAndRestore() {
        // Set a key initially.
        byte[] originalKey = getRandomBytes(CipherFactory.GCM_KEY_LENGTH);
        mCipherFactory.setKeyForTabStateStorage(originalKey);

        // Save to bundle.
        Bundle bundle = new Bundle();
        mCipherFactory.saveToBundle(bundle);
        assertTrue(bundle.containsKey(CipherFactory.BUNDLE_TAB_STATE_STORAGE_KEY));
        assertArrayEquals(
                originalKey, bundle.getByteArray(CipherFactory.BUNDLE_TAB_STATE_STORAGE_KEY));

        // Create a new factory and restore from bundle.
        CipherFactory newCipherFactory = new CipherFactory();
        newCipherFactory.restoreFromBundle(bundle);
        assertArrayEquals(originalKey, newCipherFactory.getKeyForTabStateStorage());

        // Attempt to restore with a different key when one already exists.
        byte[] differentKey = getRandomBytes(CipherFactory.GCM_KEY_LENGTH);
        Bundle differentBundle = new Bundle();
        differentBundle.putByteArray(CipherFactory.BUNDLE_TAB_STATE_STORAGE_KEY, differentKey);
        newCipherFactory.restoreFromBundle(differentBundle);
        assertArrayEquals(originalKey, newCipherFactory.getKeyForTabStateStorage());

        // Ensure GCM key and tab state storage key are independent.
        Bundle gcmBundle = new Bundle();
        gcmBundle.putByteArray(
                CipherFactory.BUNDLE_KEY_GCM, getRandomBytes(CipherFactory.GCM_KEY_LENGTH));
        gcmBundle.putByteArray(CipherFactory.BUNDLE_TAB_STATE_STORAGE_KEY, differentKey);

        CipherFactory anotherCipherFactory = new CipherFactory();
        assertTrue(anotherCipherFactory.restoreFromBundle(gcmBundle));
        assertArrayEquals(differentKey, anotherCipherFactory.getKeyForTabStateStorage());
        assertNotNull(anotherCipherFactory.getGcmKey(false));
    }

    @Test
    @SmallTest
    @UiThreadTest
    public void testEnsureGcmKeyInitializesKeyBeforeEncrypt() {
        assertNull(mCipherFactory.getGcmKey(false));

        mCipherFactory.ensureGcmKey();
        assertNotNull(mCipherFactory.getGcmKey(false));

        Bundle savedBundle = new Bundle();
        mCipherFactory.saveToBundle(savedBundle);
        assertTrue(savedBundle.containsKey(CipherFactory.BUNDLE_KEY_GCM));

        // Subsequent ensureGcmKey() and encrypt() calls must keep the same key.
        mCipherFactory.ensureGcmKey();
        byte[] ciphertext = mCipherFactory.encrypt(INPUT_DATA);
        assertNotNull(ciphertext);

        CipherFactory restoredFactory = new CipherFactory();
        assertTrue(restoredFactory.restoreFromBundle(savedBundle));
        assertArrayEquals(INPUT_DATA, restoredFactory.decrypt(ciphertext));
    }

    @Test
    @SmallTest
    public void testGcmEncryptAndDecrypt() {
        byte[] ciphertext1 = mCipherFactory.encrypt(INPUT_DATA);
        assertNotNull(ciphertext1);
        assertEquals(
                CipherFactory.GCM_NONCE_LENGTH
                        + INPUT_DATA.length
                        + CipherFactory.GCM_TAG_LENGTH_BYTES,
                ciphertext1.length);
        assertArrayEquals(INPUT_DATA, mCipherFactory.decrypt(ciphertext1));

        // Repeated encryptions must use fresh random nonces.
        byte[] ciphertext2 = mCipherFactory.encrypt(INPUT_DATA);
        assertNotNull(ciphertext2);
        assertFalse(Arrays.equals(ciphertext1, ciphertext2));
        assertArrayEquals(INPUT_DATA, mCipherFactory.decrypt(ciphertext2));

        // Empty plaintext must also round-trip cleanly.
        byte[] emptyCiphertext = mCipherFactory.encrypt(new byte[0]);
        assertNotNull(emptyCiphertext);
        assertEquals(
                CipherFactory.GCM_NONCE_LENGTH + CipherFactory.GCM_TAG_LENGTH_BYTES,
                emptyCiphertext.length);
        assertArrayEquals(new byte[0], mCipherFactory.decrypt(emptyCiphertext));
    }

    @Test
    @SmallTest
    public void testGcmDecryptRejectsTamperedAndTruncated() {
        byte[] ciphertext = mCipherFactory.encrypt(INPUT_DATA);
        assertNotNull(ciphertext);

        // Tamper with nonce, ciphertext body, and authentication tag.
        int[] tamperedIndices = {0, CipherFactory.GCM_NONCE_LENGTH, ciphertext.length - 1};
        for (int index : tamperedIndices) {
            byte[] tampered = Arrays.copyOf(ciphertext, ciphertext.length);
            tampered[index] ^= 0x01;
            assertNull(mCipherFactory.decrypt(tampered));
        }

        // Truncated payloads shorter than nonce + tag must fail closed.
        assertNull(mCipherFactory.decrypt(new byte[0]));
        assertNull(
                mCipherFactory.decrypt(
                        new byte
                                [CipherFactory.GCM_NONCE_LENGTH
                                        + CipherFactory.GCM_TAG_LENGTH_BYTES
                                        - 1]));
    }

    @Test
    @SmallTest
    public void testGcmDecryptWrongKeyAndUninitialized() {
        byte[] ciphertext = mCipherFactory.encrypt(INPUT_DATA);
        assertNotNull(ciphertext);

        // Uninitialized factory must fail closed without lazily generating a key.
        CipherFactory uninitializedFactory = new CipherFactory();
        assertNull(uninitializedFactory.decrypt(ciphertext));
        assertNull(uninitializedFactory.getGcmKey(false));

        // Different initialized factory must reject the ciphertext.
        CipherFactory otherFactory = new CipherFactory();
        assertNotNull(otherFactory.encrypt(INPUT_DATA));
        assertNull(otherFactory.decrypt(ciphertext));
    }

    @Test
    @MediumTest
    @UiThreadTest
    public void testGcmSaveAndRestoreBundle() {
        // Nothing should get saved out before a GCM key exists.
        Bundle initialBundle = new Bundle();
        mCipherFactory.saveToBundle(initialBundle);
        assertFalse(initialBundle.containsKey(CipherFactory.BUNDLE_KEY_GCM));

        byte[] ciphertext = mCipherFactory.encrypt(INPUT_DATA);
        assertNotNull(ciphertext);

        Bundle savedBundle = new Bundle();
        mCipherFactory.saveToBundle(savedBundle);
        assertTrue(savedBundle.containsKey(CipherFactory.BUNDLE_KEY_GCM));

        // Restoring the same key into the same factory succeeds.
        assertTrue(mCipherFactory.restoreFromBundle(savedBundle));

        // Restoring into a fresh factory recovers the key and decrypts existing ciphertext.
        CipherFactory restoredFactory = new CipherFactory();
        assertNull(restoredFactory.getGcmKey(false));
        assertTrue(restoredFactory.restoreFromBundle(savedBundle));
        assertNotNull(restoredFactory.getGcmKey(false));
        assertArrayEquals(INPUT_DATA, restoredFactory.decrypt(ciphertext));
    }

    @Test
    @MediumTest
    @UiThreadTest
    public void testGcmBundleRestoration_NullEmptyInvalidAndDifferent() {
        assertFalse(mCipherFactory.restoreFromBundle(null));
        assertFalse(mCipherFactory.restoreFromBundle(new Bundle()));
        assertNull(mCipherFactory.getGcmKey(false));

        // Invalid GCM key length must be rejected.
        Bundle invalidBundle = new Bundle();
        invalidBundle.putByteArray(CipherFactory.BUNDLE_KEY_GCM, getRandomBytes(16));
        assertFalse(mCipherFactory.restoreFromBundle(invalidBundle));
        assertNull(mCipherFactory.getGcmKey(false));

        // Restoring a different GCM key after one is in use must fail and keep the original key.
        byte[] ciphertext = mCipherFactory.encrypt(INPUT_DATA);
        assertNotNull(ciphertext);
        Bundle differentGcmBundle = new Bundle();
        differentGcmBundle.putByteArray(
                CipherFactory.BUNDLE_KEY_GCM, getRandomBytes(CipherFactory.GCM_KEY_LENGTH));
        assertFalse(mCipherFactory.restoreFromBundle(differentGcmBundle));
        assertArrayEquals(INPUT_DATA, mCipherFactory.decrypt(ciphertext));
    }

    @Test
    @MediumTest
    public void testGcmSaveRestoreAndClearPersistableBundle() {
        assertFalse(mCipherFactory.restoreFromPersistableBundle(null));
        assertFalse(mCipherFactory.restoreFromPersistableBundle(new PersistableBundle()));

        PersistableBundle invalidBundle = new PersistableBundle();
        invalidBundle.putIntArray(
                CipherFactory.PERSISTENT_BUNDLE_KEY_GCM,
                CipherFactory.convertByteToIntArray(getRandomBytes(16)));
        assertFalse(mCipherFactory.restoreFromPersistableBundle(invalidBundle));
        assertNull(mCipherFactory.getGcmKey(false));

        PersistableBundle initialBundle = new PersistableBundle();
        mCipherFactory.saveToPersistableBundle(initialBundle);
        assertFalse(initialBundle.containsKey(CipherFactory.PERSISTENT_BUNDLE_KEY_GCM));

        byte[] ciphertext = mCipherFactory.encrypt(INPUT_DATA);
        assertNotNull(ciphertext);

        PersistableBundle savedBundle = new PersistableBundle();
        mCipherFactory.saveToPersistableBundle(savedBundle);
        assertTrue(savedBundle.containsKey(CipherFactory.PERSISTENT_BUNDLE_KEY_GCM));
        assertTrue(mCipherFactory.restoreFromPersistableBundle(savedBundle));

        CipherFactory restoredFactory = new CipherFactory();
        assertNull(restoredFactory.getGcmKey(false));
        assertTrue(restoredFactory.restoreFromPersistableBundle(savedBundle));
        assertNotNull(restoredFactory.getGcmKey(false));
        assertArrayEquals(INPUT_DATA, restoredFactory.decrypt(ciphertext));

        // Different GCM key in PersistableBundle must fail and preserve the existing key.
        PersistableBundle differentBundle = new PersistableBundle();
        differentBundle.putIntArray(
                CipherFactory.PERSISTENT_BUNDLE_KEY_GCM,
                CipherFactory.convertByteToIntArray(getRandomBytes(CipherFactory.GCM_KEY_LENGTH)));
        assertFalse(restoredFactory.restoreFromPersistableBundle(differentBundle));
        assertArrayEquals(INPUT_DATA, restoredFactory.decrypt(ciphertext));

        // Clearing persistent state must remove the GCM key.
        mCipherFactory.clearPersistentIncognitoState(savedBundle);
        assertFalse(savedBundle.containsKey(CipherFactory.PERSISTENT_BUNDLE_KEY_GCM));
    }

    @Test
    @SmallTest
    public void testPersistBytesAsInts_multipleOf4() {
        byte[] bytes = new byte[] {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16};

        int[] intArray = CipherFactory.convertByteToIntArray(bytes);
        assertArrayEquals(
                new int[] {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16}, intArray);
        assertArrayEquals(bytes, CipherFactory.convertIntToByteArray(intArray));
    }

    @Test
    @SmallTest
    public void testPersistBytesAsInts_notMultipleOf4() {
        byte[] bytes = new byte[] {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14};

        int[] intArray = CipherFactory.convertByteToIntArray(bytes);
        assertArrayEquals(new int[] {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14}, intArray);
        assertArrayEquals(bytes, CipherFactory.convertIntToByteArray(intArray));
    }
}
