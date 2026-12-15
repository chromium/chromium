// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.session_crypto;

import android.os.Bundle;
import android.os.PersistableBundle;

import androidx.annotation.AnyThread;
import androidx.annotation.UiThread;
import androidx.annotation.VisibleForTesting;

import org.chromium.base.Log;
import org.chromium.base.ThreadUtils;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;

import java.security.GeneralSecurityException;
import java.security.Key;
import java.security.SecureRandom;
import java.util.Arrays;

import javax.crypto.Cipher;
import javax.crypto.KeyGenerator;
import javax.crypto.spec.GCMParameterSpec;
import javax.crypto.spec.SecretKeySpec;

/**
 * Provides AES-256-GCM encryption for session data that is temporarily stored.
 *
 * <p>When an Activity is sent to the background, Android gives it the opportunity to save state to
 * restore a user's session when the Activity is restarted. In addition to saving state to disk,
 * Android has a mechanism for saving instance state through {@link Bundle}s, which help
 * differentiate between users pausing and ending a session:
 *
 * <ul>
 *   <li>If the Activity is killed in the background (e.g. to free up resources for other
 *       Activities), Android gives a {@link Bundle} to the Activity when the user restarts the
 *       Activity. The {@link Bundle} is expected to be small and fast to generate, and is managed
 *       by Android.
 *   <li>If the Activity was explicitly killed (e.g. the user swiped away the task from Recent
 *       Tasks), Android does not restore the {@link Bundle} when the user restarts the Activity.
 * </ul>
 *
 * <p>To securely save temporary session data to disk:
 *
 * <ul>
 *   <li>Encrypt data with {@link SessionStateCryptor#encrypt(byte[])} before storing it.
 *   <li>Store encryption parameters in the Bundle via {@link
 *       SessionStateCryptor#saveToBundle(Bundle)}.
 * </ul>
 *
 * <p>Explicitly ending the session destroys the {@link Bundle}, making the previous session's data
 * unreadable.
 *
 * <p>WARNING: This class should not be used for any other purpose. It is not a general-purpose
 * encryption class.
 *
 * <p>NOTE: The new encryption key for tab state storage is cryptographically sound. However, it is
 * only used in C++ for the new tab state storage system and its presence here is entirely to
 * continue to leverage the existing bundle based persistence mechanism described above.
 */
@AnyThread
@NullMarked
public class SessionStateCryptor {
    private static final String TAG = "SessionStateCryptor";

    // Constants for AES-256-GCM encryption.
    static final int GCM_KEY_LENGTH = 32;
    static final int GCM_NONCE_LENGTH = 12;
    private static final int GCM_TAG_LENGTH_BITS = 128;
    static final int GCM_TAG_LENGTH_BYTES = GCM_TAG_LENGTH_BITS / 8;
    // Keep legacy CipherFactory bundle key prefixes for upgrade compatibility.
    static final String BUNDLE_KEY_GCM =
            "org.chromium.content.browser.crypto.CipherFactory.KEY_GCM";
    static final String PERSISTENT_BUNDLE_KEY_GCM =
            "org.chromium.content.browser.crypto.CipherFactory.Persistent.KEY_GCM";

    // Constants for C++ TabStateStorage encryption.
    static final String BUNDLE_TAB_STATE_STORAGE_KEY =
            "org.chromium.content.browser.crypto.CipherFactory.TAB_STATE_STORAGE_KEY";
    static final String PERSISTENT_BUNDLE_TAB_STATE_STORAGE_KEY =
            "org.chromium.content.browser.crypto.CipherFactory.Persistent.TAB_STATE_STORAGE_KEY";

    /** Protects {@link #mGcmKey} and {@link #mHasClearedKeys} across threads. */
    private final Object mGcmKeyLock = new Object();

    /** Holds the AES-256-GCM key used by {@link #encrypt(byte[])} and {@link #decrypt(byte[])}. */
    private @Nullable Key mGcmKey;

    /** Whether {@link #clearKeys()} has run on this instance. Guarded by {@link #mGcmKeyLock}. */
    private boolean mHasClearedKeys;

    /**
     * Holds the encryption key for tab state storage. This is the key for the new TabStateStorage.
     */
    private byte @Nullable [] mTabStateStorageKey;

    /**
     * Constructor for a new {@link SessionStateCryptor}. Each SessionStateCryptor will use
     * different encryption keys.
     */
    public SessionStateCryptor() {}

    /** Sets the encryption key for tab state storage, this key comes from C++. */
    public void setKeyForTabStateStorage(byte[] key) {
        ThreadUtils.assertOnUiThread();
        assert mTabStateStorageKey == null;
        mTabStateStorageKey = key.clone();
    }

    /** Returns a copy of the encryption key for tab state storage. */
    public byte @Nullable [] getKeyForTabStateStorage() {
        ThreadUtils.assertOnUiThread();
        return mTabStateStorageKey != null ? mTabStateStorageKey.clone() : null;
    }

    /**
     * Clears all in-memory encryption keys so subsequent sessions generate fresh keys and no stale
     * keys are persisted into future Bundles. Must be called on the UI thread.
     */
    @UiThread
    public void clearKeys() {
        ThreadUtils.assertOnUiThread();
        // mGcmKey and mHasClearedKeys are accessed off the UI thread by getGcmKey() and
        // updateGcmKey().
        synchronized (mGcmKeyLock) {
            mGcmKey = null;
            mHasClearedKeys = true;
        }
        if (mTabStateStorageKey != null) {
            Arrays.fill(mTabStateStorageKey, (byte) 0);
            mTabStateStorageKey = null;
        }
    }

    /**
     * Ensures the AES-256-GCM key is initialized synchronously. Callers that run {@link
     * #encrypt(byte[])} asynchronously after triggering persistence should call this synchronously
     * beforehand so {@link #saveToBundle(Bundle)} and {@link
     * #saveToPersistableBundle(PersistableBundle)} persist the key.
     */
    public void ensureGcmKey() {
        getGcmKey(/* generateIfNeeded= */ true);
    }

    /**
     * Encrypts {@code plaintext} using AES-256-GCM with a freshly generated random 12-byte nonce.
     *
     * <p>The returned buffer has the format: {@code nonce (12 bytes) || ciphertext || tag (16
     * bytes)}.
     *
     * @param plaintext Data to encrypt.
     * @return Encrypted payload with prepended nonce and appended authentication tag, or null if
     *     encryption failed.
     */
    public byte @Nullable [] encrypt(byte[] plaintext) {
        Key gcmKey = getGcmKey(/* generateIfNeeded= */ true);
        if (gcmKey == null) {
            Log.e(TAG, "Error in creating GCM key.");
            return null;
        }

        try {
            byte[] nonce = new byte[GCM_NONCE_LENGTH];
            new SecureRandom().nextBytes(nonce);

            Cipher cipher = Cipher.getInstance("AES/GCM/NoPadding");
            cipher.init(
                    Cipher.ENCRYPT_MODE, gcmKey, new GCMParameterSpec(GCM_TAG_LENGTH_BITS, nonce));

            byte[] encrypted = cipher.doFinal(plaintext);
            byte[] output = new byte[GCM_NONCE_LENGTH + encrypted.length];
            System.arraycopy(nonce, 0, output, 0, GCM_NONCE_LENGTH);
            System.arraycopy(encrypted, 0, output, GCM_NONCE_LENGTH, encrypted.length);
            return output;
        } catch (GeneralSecurityException e) {
            Log.e(TAG, "Error in encrypting data with AES-GCM.");
            return null;
        }
    }

    /**
     * Decrypts and authenticates a payload produced by {@link #encrypt(byte[])}.
     *
     * @param ciphertext Encrypted buffer formatted as {@code nonce (12 bytes) || ciphertext || tag
     *     (16 bytes)}.
     * @return Decrypted plaintext, or null if decryption or authentication failed.
     */
    public byte @Nullable [] decrypt(byte[] ciphertext) {
        if (ciphertext.length < GCM_NONCE_LENGTH + GCM_TAG_LENGTH_BYTES) {
            Log.e(TAG, "Ciphertext is too short.");
            return null;
        }

        Key gcmKey = getGcmKey(/* generateIfNeeded= */ false);
        if (gcmKey == null) {
            return null;
        }

        try {
            Cipher cipher = Cipher.getInstance("AES/GCM/NoPadding");
            GCMParameterSpec gcmParams =
                    new GCMParameterSpec(GCM_TAG_LENGTH_BITS, ciphertext, 0, GCM_NONCE_LENGTH);
            cipher.init(Cipher.DECRYPT_MODE, gcmKey, gcmParams);
            return cipher.doFinal(
                    ciphertext, GCM_NONCE_LENGTH, ciphertext.length - GCM_NONCE_LENGTH);
        } catch (GeneralSecurityException e) {
            Log.e(TAG, "Error in decrypting data with AES-GCM.");
            return null;
        }
    }

    /**
     * Returns the AES-256-GCM key, generating one lazily if requested.
     *
     * @param generateIfNeeded Generates a key if none is present.
     * @return The GCM key, or null if none exists or generation failed.
     */
    @VisibleForTesting
    @Nullable Key getGcmKey(boolean generateIfNeeded) {
        synchronized (mGcmKeyLock) {
            if (mGcmKey == null && generateIfNeeded) {
                try {
                    SecureRandom random = new SecureRandom();
                    KeyGenerator generator = KeyGenerator.getInstance("AES");
                    generator.init(GCM_KEY_LENGTH * 8, random);
                    mGcmKey = generator.generateKey();
                } catch (GeneralSecurityException e) {
                    Log.e(TAG, "Couldn't get AES-GCM key generator instance.");
                    return null;
                }
            }
            return mGcmKey;
        }
    }

    /**
     * Saves the encryption data in a bundle. Expected to be called when an Activity saves its state
     * before being sent to the background.
     *
     * <p>A fresh random nonce is prepended to each encrypted payload rather than stored in the
     * bundle, and staleness is detected via the authentication tag.
     *
     * @param outState The data bundle to store data into.
     */
    public void saveToBundle(Bundle outState) {
        saveGcmKey(outState);
        saveTabStateStorageKey(outState);
    }

    /**
     * Restores the encryption key from the given Bundle. Expected to be called when an Activity is
     * being restored after being killed in the background. If the Activity was explicitly killed by
     * the user, Android gives no Bundle (and therefore no key). Must be called on the UI thread.
     *
     * <p>Once {@link #clearKeys()} has run on this instance, stale Bundles cannot repopulate
     * cleared key slots, though a Bundle matching an active in-memory key still returns true.
     *
     * @param savedInstanceState Bundle containing the Activity's previous state. Null if the user
     *     explicitly killed the Activity.
     * @return True if the GCM key was restored from the Bundle or matched the key already in use.
     */
    @UiThread
    public boolean restoreFromBundle(@Nullable Bundle savedInstanceState) {
        ThreadUtils.assertOnUiThread();
        if (savedInstanceState == null) return false;

        byte[] wrappedGcmKey = savedInstanceState.getByteArray(BUNDLE_KEY_GCM);
        boolean success = updateGcmKey(wrappedGcmKey);
        // This may not be present in all bundles.
        restoreTabStateStorageKey(savedInstanceState);

        return success;
    }

    private void saveGcmKey(Bundle outState) {
        Key gcmKey = getGcmKey(/* generateIfNeeded= */ false);
        if (gcmKey == null) return;

        byte[] wrappedGcmKey = gcmKey.getEncoded();
        if (wrappedGcmKey != null) {
            outState.putByteArray(BUNDLE_KEY_GCM, wrappedGcmKey);
        }
    }

    /**
     * Saves the encryption data in a PersistableBundle. Expected to be called when an Activity
     * saves its state before being sent to the background, particularly during a device reboot or
     * app update.
     *
     * <p>A fresh random nonce is prepended to each encrypted payload rather than stored in the
     * bundle, and staleness is detected via the authentication tag.
     *
     * @param outPersistentState The data bundle to store data into.
     */
    public void saveToPersistableBundle(PersistableBundle outPersistentState) {
        Key gcmKey = getGcmKey(/* generateIfNeeded= */ false);
        if (gcmKey == null) return;

        byte[] wrappedGcmKey = gcmKey.getEncoded();
        if (wrappedGcmKey == null) return;

        outPersistentState.putIntArray(
                PERSISTENT_BUNDLE_KEY_GCM, convertByteToIntArray(wrappedGcmKey));
    }

    /**
     * Restores the encryption key from the given PersistableBundle. Expected to be called when an
     * Activity is being restored after a device reboot or app update.
     *
     * <p>Once {@link #clearKeys()} has run on this instance, stale PersistableBundles cannot
     * repopulate cleared key slots, though a PersistableBundle matching an active in-memory key
     * still returns true.
     *
     * @param persistentState PersistableBundle containing the Activity's previous state, or null if
     *     none was saved.
     * @return True if the GCM key was restored from the PersistableBundle or matched the key
     *     already in use.
     */
    public boolean restoreFromPersistableBundle(@Nullable PersistableBundle persistentState) {
        if (persistentState == null) return false;

        int[] intGcmKey = persistentState.getIntArray(PERSISTENT_BUNDLE_KEY_GCM);
        byte[] wrappedGcmKey = intGcmKey != null ? convertIntToByteArray(intGcmKey) : null;
        return updateGcmKey(wrappedGcmKey);
    }

    /** Clears state related to incognito from the PersistableBundle. */
    public void clearPersistentIncognitoState(PersistableBundle persistentState) {
        persistentState.remove(PERSISTENT_BUNDLE_KEY_GCM);
    }

    private boolean updateGcmKey(byte @Nullable [] wrappedGcmKey) {
        if (wrappedGcmKey == null) return false;

        if (wrappedGcmKey.length != GCM_KEY_LENGTH) {
            Log.e(TAG, "Error in restoring GCM key: invalid key length.");
            return false;
        }

        synchronized (mGcmKeyLock) {
            if (mGcmKey != null) {
                byte[] existingGcmKey = mGcmKey.getEncoded();
                if (existingGcmKey == null || !constantTimeCompare(existingGcmKey, wrappedGcmKey)) {
                    Log.e(TAG, "Attempted to restore different GCM key.");
                    return false;
                }
            } else if (mHasClearedKeys) {
                return false;
            } else {
                mGcmKey = new SecretKeySpec(wrappedGcmKey, "AES");
            }
            return true;
        }
    }

    private void saveTabStateStorageKey(Bundle outState) {
        ThreadUtils.assertOnUiThread();
        if (mTabStateStorageKey != null) {
            outState.putByteArray(BUNDLE_TAB_STATE_STORAGE_KEY, mTabStateStorageKey.clone());
        }
    }

    private void restoreTabStateStorageKey(Bundle savedInstanceState) {
        ThreadUtils.assertOnUiThread();
        byte[] key = savedInstanceState.getByteArray(BUNDLE_TAB_STATE_STORAGE_KEY);
        if (key != null) {
            if (mTabStateStorageKey == null) {
                if (!hasClearedKeys()) {
                    mTabStateStorageKey = key.clone();
                }
            } else if (!constantTimeCompare(mTabStateStorageKey, key)) {
                Log.e(TAG, "Attempted to restore different tab state storage key.");
            }
        }
    }

    private boolean hasClearedKeys() {
        synchronized (mGcmKeyLock) {
            return mHasClearedKeys;
        }
    }

    private static boolean constantTimeCompare(byte[] a, byte[] b) {
        if (a.length != b.length) return false;

        int ret = 0;
        for (int i = 0; i < a.length; i++) {
            ret |= (a[i] ^ b[i]);
        }
        // `ret` is non-zero iff some `a[i] ^ b[i]` differed.
        return ret == 0;
    }

    @VisibleForTesting
    static int[] convertByteToIntArray(byte[] bytes) {
        int[] intArray = new int[bytes.length];
        for (int i = 0; i < bytes.length; i++) {
            intArray[i] = (int) bytes[i];
        }
        return intArray;
    }

    @VisibleForTesting
    static byte[] convertIntToByteArray(int[] integers) {
        byte[] bytes = new byte[integers.length];
        for (int i = 0; i < integers.length; i++) {
            bytes[i] = (byte) integers[i];
            assert (int) bytes[i] == integers[i]
                    : "All integers should be in the range of possible byte values.";
        }
        return bytes;
    }
}
