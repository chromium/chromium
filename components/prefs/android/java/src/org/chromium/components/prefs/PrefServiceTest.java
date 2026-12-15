// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// generate_java_test.py

package org.chromium.components.prefs;

import static org.junit.Assert.assertEquals;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.doReturn;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;

import org.chromium.base.test.BaseRobolectricTestRunner;

/** Unit tests for {@link PrefService}. */
@RunWith(BaseRobolectricTestRunner.class)
public class PrefServiceTest {
    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();
    private static final String PREF = "42";
    private static final long NATIVE_HANDLE = 117;
    @Mock private PrefService.Natives mNativeMock;
    @Mock private PrefChangeRegistrar.PrefObserver mObserver;

    PrefService mPrefService;

    @Before
    public void setUp() {
        PrefServiceJni.setInstanceForTesting(mNativeMock);
        mPrefService = new PrefService(NATIVE_HANDLE);
    }

    @Test
    public void testGetBoolean() {
        boolean expected = false;

        doReturn(expected).when(mNativeMock).getBoolean(NATIVE_HANDLE, PREF);

        assertEquals(expected, mPrefService.getBoolean(PREF));
    }

    @Test
    public void testSetBoolean() {
        boolean value = true;

        mPrefService.setBoolean(PREF, value);

        verify(mNativeMock).setBoolean(eq(NATIVE_HANDLE), eq(PREF), eq(value));
    }

    @Test
    public void testGetInteger() {
        int expected = 26;

        doReturn(expected).when(mNativeMock).getInteger(NATIVE_HANDLE, PREF);

        assertEquals(expected, mPrefService.getInteger(PREF));
    }

    @Test
    public void testSetInteger() {
        int value = 62;

        mPrefService.setInteger(PREF, value);

        verify(mNativeMock).setInteger(eq(NATIVE_HANDLE), eq(PREF), eq(value));
    }

    @Test
    public void testGetDouble() {
        double expected = 1.23;

        doReturn(expected).when(mNativeMock).getDouble(NATIVE_HANDLE, PREF);

        assertEquals(expected, mPrefService.getDouble(PREF), 0.01f);
    }

    @Test
    public void testSetDouble() {
        double value = 12.34;

        mPrefService.setDouble(PREF, value);

        verify(mNativeMock).setDouble(eq(NATIVE_HANDLE), eq(PREF), eq(value));
    }

    @Test
    public void testGetLong() {
        long expected = 123L;

        doReturn(expected).when(mNativeMock).getLong(NATIVE_HANDLE, PREF);

        assertEquals(expected, mPrefService.getLong(PREF));
    }

    @Test
    public void testSetLong() {
        long value = 123L;

        mPrefService.setLong(PREF, value);

        verify(mNativeMock).setLong(eq(NATIVE_HANDLE), eq(PREF), eq(value));
    }

    @Test
    public void testGetString() {
        String expected = "foo";

        doReturn(expected).when(mNativeMock).getString(NATIVE_HANDLE, PREF);

        assertEquals(expected, mPrefService.getString(PREF));
    }

    @Test
    public void testSetString() {
        String value = "bar";

        mPrefService.setString(PREF, value);

        verify(mNativeMock).setString(eq(NATIVE_HANDLE), eq(PREF), eq(value));
    }

    @Test
    public void testIsManaged() {
        for (boolean expected : new boolean[] {false, true}) {
            doReturn(expected).when(mNativeMock).isManagedPreference(NATIVE_HANDLE, PREF);
            assertEquals(expected, mPrefService.isManagedPreference(PREF));
        }
    }

    @Test
    public void testHasRecommendation() {
        for (boolean expected : new boolean[] {false, true}) {
            doReturn(expected).when(mNativeMock).hasRecommendation(NATIVE_HANDLE, PREF);
            assertEquals(expected, mPrefService.hasRecommendation(PREF));
        }
    }

    @Test
    public void testIsFollowingRecommendation() {
        for (boolean expected : new boolean[] {false, true}) {
            doReturn(expected).when(mNativeMock).isFollowingRecommendation(NATIVE_HANDLE, PREF);
            assertEquals(expected, mPrefService.isFollowingRecommendation(PREF));
        }
    }

    @Test
    public void testIsRecommended() {
        for (boolean expected : new boolean[] {false, true}) {
            doReturn(expected).when(mNativeMock).isRecommendedPreference(NATIVE_HANDLE, PREF);
            assertEquals(expected, mPrefService.isRecommendedPreference(PREF));
        }
    }

    @Test
    public void testIsDefaultValuePreference() {
        for (boolean expected : new boolean[] {false, true}) {
            doReturn(expected).when(mNativeMock).isDefaultValuePreference(NATIVE_HANDLE, PREF);
            assertEquals(expected, mPrefService.isDefaultValuePreference(PREF));
        }
    }

    @Test
    public void testFakePrefChangeRegistrar_NotifiesOnChange() {
        PrefService prefs = PrefService.createForTesting();
        PrefChangeRegistrar registrar = prefs.createPrefChangeRegistrar();
        registrar.addObserver(PREF, mObserver);

        prefs.setInteger(PREF, 1);
        verify(mObserver).onPreferenceChange();

        prefs.setInteger(PREF, 2);
        verify(mObserver, times(2)).onPreferenceChange();

        prefs.setInteger("other", 1);
        verify(mObserver, times(2)).onPreferenceChange();
    }

    @Test
    public void testFakePrefChangeRegistrar_DoesNotNotifyOnSameValue() {
        PrefService prefs = PrefService.createForTesting();
        PrefChangeRegistrar registrar = prefs.createPrefChangeRegistrar();
        registrar.addObserver(PREF, mObserver);

        prefs.setBoolean(PREF, true);
        prefs.setBoolean(PREF, true);
        verify(mObserver).onPreferenceChange();
    }

    @Test
    public void testFakePrefChangeRegistrar_NotifiesOnClearPref() {
        PrefService prefs = PrefService.createForTesting();
        PrefChangeRegistrar registrar = prefs.createPrefChangeRegistrar();
        prefs.setString(PREF, "foo");
        registrar.addObserver(PREF, mObserver);

        prefs.clearPref(PREF);
        verify(mObserver).onPreferenceChange();

        // Clearing an unset pref does not change it.
        prefs.clearPref(PREF);
        verify(mObserver).onPreferenceChange();
    }

    @Test
    public void testFakePrefChangeRegistrar_DoesNotNotifyAfterRemoveObserver() {
        PrefService prefs = PrefService.createForTesting();
        PrefChangeRegistrar registrar = prefs.createPrefChangeRegistrar();
        registrar.addObserver(PREF, mObserver);
        registrar.removeObserver(PREF);

        prefs.setInteger(PREF, 1);
        verify(mObserver, never()).onPreferenceChange();
    }

    @Test
    public void testFakePrefChangeRegistrar_DoesNotNotifyAfterDestroy() {
        PrefService prefs = PrefService.createForTesting();
        PrefChangeRegistrar registrar = prefs.createPrefChangeRegistrar();
        registrar.addObserver(PREF, mObserver);
        registrar.destroy();

        prefs.setInteger(PREF, 1);
        verify(mObserver, never()).onPreferenceChange();
    }

    @Test
    public void testFakePrefChangeRegistrar_DoesNotNotifyRegistrarDestroyedDuringNotification() {
        PrefService prefs = PrefService.createForTesting();
        PrefChangeRegistrar first = prefs.createPrefChangeRegistrar();
        PrefChangeRegistrar second = prefs.createPrefChangeRegistrar();
        first.addObserver(PREF, second::destroy);
        second.addObserver(PREF, mObserver);

        prefs.setInteger(PREF, 1);
        verify(mObserver, never()).onPreferenceChange();
    }

    @Test
    public void testGetDictionaryInteger() {
        doReturn(3).when(mNativeMock).getDictionaryInteger(NATIVE_HANDLE, PREF, "key");

        assertEquals(3, mPrefService.getDictionaryInteger(PREF, "key"));
    }

    @Test
    public void testSetDictionaryLong() {
        mPrefService.setDictionaryLong(PREF, "key", 5L);

        verify(mNativeMock).setDictionaryLong(eq(NATIVE_HANDLE), eq(PREF), eq("key"), eq(5L));
    }

    @Test
    public void testFakeDictionary() {
        PrefService prefs = PrefService.createForTesting();
        assertEquals(0, prefs.getDictionaryInteger(PREF, "a"));
        assertEquals(0L, prefs.getDictionaryLong(PREF + "long", "a"));

        prefs.setDictionaryInteger(PREF, "a.b", 1);
        prefs.setDictionaryInteger(PREF, "c", 2);
        prefs.setDictionaryLong(PREF + "long", "a", 3L);

        assertEquals(1, prefs.getDictionaryInteger(PREF, "a.b"));
        assertEquals(2, prefs.getDictionaryInteger(PREF, "c"));
        assertEquals(3L, prefs.getDictionaryLong(PREF + "long", "a"));
        assertEquals(0, prefs.getDictionaryInteger(PREF, "a"));
    }

    @Test
    public void testFakeDictionary_NotifiesOnChange() {
        PrefService prefs = PrefService.createForTesting();
        PrefChangeRegistrar registrar = prefs.createPrefChangeRegistrar();
        registrar.addObserver(PREF, mObserver);

        prefs.setDictionaryInteger(PREF, "a", 1);
        prefs.setDictionaryInteger(PREF, "a", 1);
        verify(mObserver, times(1)).onPreferenceChange();

        prefs.setDictionaryInteger(PREF, "a", 2);
        verify(mObserver, times(2)).onPreferenceChange();
    }
}
