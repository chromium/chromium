// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.components.web_distiller.core;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertThrows;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.inOrder;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import org.jni_zero.JniUniquePtr;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.InOrder;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.components.web_distiller.core.DistilledPagePrefs.NativeDistilledPagePrefsObserverAndroid;
import org.chromium.mojo.bindings.DeserializationException;
import org.chromium.web_distiller.mojom.FontFamily;
import org.chromium.web_distiller.mojom.Theme;

/** Unit tests for {@link DistilledPagePrefs} observer and pref delegation contracts. */
@RunWith(BaseRobolectricTestRunner.class)
public class DistilledPagePrefsTest {
    private static final long NATIVE_PREFS_PTR = 200L;
    private static final long NATIVE_PREFS_ANDROID_PTR = 300L;

    @Rule
    public final MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Mock private DistilledPagePrefs.Natives mPrefsJni;
    @Mock private DistilledPagePrefs.Observer mObserver;
    @Mock private DistilledPagePrefs.Observer mOtherObserver;
    @Mock private JniUniquePtr<NativeDistilledPagePrefsObserverAndroid> mObserverNativePtr;

    private DistilledPagePrefs mPrefs;

    @Before
    public void setUp() {
        DistilledPagePrefsJni.setInstanceForTesting(mPrefsJni);
        when(mPrefsJni.init(any(), eq(NATIVE_PREFS_PTR))).thenReturn(NATIVE_PREFS_ANDROID_PTR);
        mPrefs = new DistilledPagePrefs(NATIVE_PREFS_PTR);
    }

    @Test
    public void testAddAndRemoveObserver_deduplicatesAndDestroysNativeWrapper() {
        when(mPrefsJni.initObserverAndroid(any())).thenReturn(mObserverNativePtr);

        assertTrue(mPrefs.addObserver(mObserver));
        // Adding the same observer twice must be a no-op and return false.
        assertFalse(mPrefs.addObserver(mObserver));
        verify(mPrefsJni, times(1)).initObserverAndroid(any());
        verify(mPrefsJni, times(1)).addObserver(NATIVE_PREFS_ANDROID_PTR, mObserverNativePtr);

        // Removing an unregistered observer must return false without touching JNI.
        assertFalse(mPrefs.removeObserver(mOtherObserver));
        verify(mPrefsJni, never()).removeObserver(eq(NATIVE_PREFS_ANDROID_PTR), any());

        assertTrue(mPrefs.removeObserver(mObserver));
        InOrder inOrder = inOrder(mPrefsJni, mObserverNativePtr);
        inOrder.verify(mPrefsJni).removeObserver(NATIVE_PREFS_ANDROID_PTR, mObserverNativePtr);
        inOrder.verify(mObserverNativePtr).destroy();

        // Removing a second time returns false and does not double-destroy.
        assertFalse(mPrefs.removeObserver(mObserver));
        verify(mObserverNativePtr, times(1)).destroy();
    }

    @Test
    public void testPrefGettersAndSetters_delegateToJniWhenActive() {
        mPrefs.setFontFamily(FontFamily.SERIF);
        verify(mPrefsJni).setFontFamily(NATIVE_PREFS_ANDROID_PTR, FontFamily.SERIF);

        when(mPrefsJni.getFontFamily(NATIVE_PREFS_ANDROID_PTR)).thenReturn(FontFamily.MONOSPACE);
        assertEquals(FontFamily.MONOSPACE, mPrefs.getFontFamily());

        mPrefs.setUserPrefTheme(Theme.DARK);
        verify(mPrefsJni).setUserPrefTheme(NATIVE_PREFS_ANDROID_PTR, Theme.DARK);

        mPrefs.setDefaultTheme(Theme.SEPIA);
        verify(mPrefsJni).setDefaultTheme(NATIVE_PREFS_ANDROID_PTR, Theme.SEPIA);

        when(mPrefsJni.getTheme(NATIVE_PREFS_ANDROID_PTR)).thenReturn(Theme.DARK);
        assertEquals(Theme.DARK, mPrefs.getTheme());

        mPrefs.setFontScaling(1.75f);
        verify(mPrefsJni).setUserPrefFontScaling(NATIVE_PREFS_ANDROID_PTR, 1.75f);

        when(mPrefsJni.getFontScaling(NATIVE_PREFS_ANDROID_PTR)).thenReturn(1.75f);
        assertEquals(1.75f, mPrefs.getFontScaling(), 1e-5f);

        mPrefs.setLinksEnabled(false);
        verify(mPrefsJni).setLinksEnabled(NATIVE_PREFS_ANDROID_PTR, false);

        when(mPrefsJni.getLinksEnabled(NATIVE_PREFS_ANDROID_PTR)).thenReturn(false);
        assertFalse(mPrefs.getLinksEnabled());
    }

    @Test
    public void testInvalidEnumValues_throwBeforeCallingJni() {
        assertThrows(DeserializationException.class, () -> mPrefs.setFontFamily(-1));
        assertThrows(
                DeserializationException.class,
                () -> mPrefs.setFontFamily(FontFamily.MAX_VALUE + 1));
        assertThrows(DeserializationException.class, () -> mPrefs.setUserPrefTheme(-1));
        assertThrows(
                DeserializationException.class, () -> mPrefs.setUserPrefTheme(Theme.MAX_VALUE + 1));

        verify(mPrefsJni, never()).setFontFamily(eq(NATIVE_PREFS_ANDROID_PTR), anyInt());
        verify(mPrefsJni, never()).setUserPrefTheme(eq(NATIVE_PREFS_ANDROID_PTR), anyInt());
    }

    @Test
    public void testAllValidEnumValues_areAccepted() {
        for (int font = FontFamily.MIN_VALUE; font <= FontFamily.MAX_VALUE; font++) {
            mPrefs.setFontFamily(font);
            verify(mPrefsJni).setFontFamily(NATIVE_PREFS_ANDROID_PTR, font);
        }
        for (int theme = Theme.MIN_VALUE; theme <= Theme.MAX_VALUE; theme++) {
            mPrefs.setUserPrefTheme(theme);
            verify(mPrefsJni).setUserPrefTheme(NATIVE_PREFS_ANDROID_PTR, theme);
        }
    }
}
