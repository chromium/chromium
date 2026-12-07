// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.components.web_distiller.core;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.inOrder;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.verifyNoMoreInteractions;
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

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.components.web_distiller.core.DistilledPagePrefs.NativeDistilledPagePrefsObserverAndroid;
import org.chromium.web_distiller.mojom.FontFamily;
import org.chromium.web_distiller.mojom.Theme;

/** Unit tests for {@link WebDistillerService} and {@link DistilledPagePrefs} teardown. */
@RunWith(BaseRobolectricTestRunner.class)
public class WebDistillerServiceTest {
    private static final long NATIVE_SERVICE_ANDROID_PTR = 100L;
    private static final long NATIVE_DISTILLED_PAGE_PREFS_PTR = 200L;
    private static final long NATIVE_DISTILLED_PAGE_PREFS_ANDROID_PTR = 300L;

    @Rule public final MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private WebDistillerService.Natives mWebDistillerServiceJni;
    @Mock private DistilledPagePrefs.Natives mDistilledPagePrefsJni;
    @Mock private DistilledPagePrefs.Observer mObserver;
    @Mock private JniUniquePtr<NativeDistilledPagePrefsObserverAndroid> mObserverNativePtr;

    @Before
    public void setUp() {
        WebDistillerServiceJni.setInstanceForTesting(mWebDistillerServiceJni);
        DistilledPagePrefsJni.setInstanceForTesting(mDistilledPagePrefsJni);
    }

    @Test
    public void testDestroy_DestroysNativePeersAndObserversAndGuardsPostDestroyCalls() {
        when(mWebDistillerServiceJni.getDistilledPagePrefsPtr(NATIVE_SERVICE_ANDROID_PTR))
                .thenReturn(NATIVE_DISTILLED_PAGE_PREFS_PTR);
        when(mDistilledPagePrefsJni.init(any(), eq(NATIVE_DISTILLED_PAGE_PREFS_PTR)))
                .thenReturn(NATIVE_DISTILLED_PAGE_PREFS_ANDROID_PTR);
        when(mDistilledPagePrefsJni.initObserverAndroid(any())).thenReturn(mObserverNativePtr);

        WebDistillerService service = WebDistillerService.create(NATIVE_SERVICE_ANDROID_PTR);
        DistilledPagePrefs prefs = service.getDistilledPagePrefs();
        verify(mWebDistillerServiceJni).getDistilledPagePrefsPtr(NATIVE_SERVICE_ANDROID_PTR);
        verify(mDistilledPagePrefsJni).init(eq(prefs), eq(NATIVE_DISTILLED_PAGE_PREFS_PTR));

        assertTrue(prefs.addObserver(mObserver));
        verify(mDistilledPagePrefsJni).initObserverAndroid(any());
        verify(mDistilledPagePrefsJni)
                .addObserver(NATIVE_DISTILLED_PAGE_PREFS_ANDROID_PTR, mObserverNativePtr);

        service.destroy();

        InOrder inOrder =
                inOrder(mDistilledPagePrefsJni, mObserverNativePtr, mWebDistillerServiceJni);
        inOrder.verify(mDistilledPagePrefsJni)
                .removeObserver(NATIVE_DISTILLED_PAGE_PREFS_ANDROID_PTR, mObserverNativePtr);
        inOrder.verify(mObserverNativePtr).destroy();
        inOrder.verify(mDistilledPagePrefsJni).destroy(NATIVE_DISTILLED_PAGE_PREFS_ANDROID_PTR);
        inOrder.verify(mWebDistillerServiceJni).destroy(NATIVE_SERVICE_ANDROID_PTR);

        // Repeat destroy() and late UI calls after teardown must be safe no-ops.
        service.destroy();
        assertFalse(prefs.addObserver(mObserver));
        assertFalse(prefs.removeObserver(mObserver));
        prefs.setFontFamily(FontFamily.SERIF);
        prefs.setUserPrefTheme(Theme.DARK);
        prefs.setDefaultTheme(Theme.SEPIA);
        prefs.setFontScaling(/* scaling= */ 1.5f);
        prefs.setLinksEnabled(/* enabled= */ false);
        assertEquals(FontFamily.SANS_SERIF, prefs.getFontFamily());
        assertEquals(Theme.LIGHT, prefs.getTheme());
        assertEquals(1.0f, prefs.getFontScaling(), 1e-5f);
        assertTrue(prefs.getLinksEnabled());

        verifyNoMoreInteractions(
                mDistilledPagePrefsJni, mObserverNativePtr, mWebDistillerServiceJni);
    }
}
