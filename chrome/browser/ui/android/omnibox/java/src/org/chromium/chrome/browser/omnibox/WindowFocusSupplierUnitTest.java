// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.omnibox;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.anyBoolean;
import static org.mockito.Mockito.doReturn;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.verify;

import android.app.Activity;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;
import org.robolectric.Robolectric;
import org.robolectric.android.controller.ActivityController;

import org.chromium.base.Callback;
import org.chromium.base.supplier.MonotonicObservableSupplier.NotifyBehavior;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.chrome.browser.lifecycle.ActivityLifecycleDispatcher;
import org.chromium.ui.base.TestActivity;
import org.chromium.ui.base.WindowAndroid;

import java.lang.ref.WeakReference;

/** Unit tests for {@link WindowFocusSupplier}. */
@RunWith(BaseRobolectricTestRunner.class)
public class WindowFocusSupplierUnitTest {
    @Rule
    public final MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Mock private ActivityLifecycleDispatcher mActivityLifecycleDispatcher;
    @Mock private WindowAndroid mWindowAndroid;
    @Mock private Callback<Boolean> mObserver;

    private ActivityController<TestActivity> mActivityController;
    private WindowFocusSupplier mWindowFocusSupplier;

    @Before
    public void setUp() {
        mActivityController = Robolectric.buildActivity(TestActivity.class).setup();
        mWindowFocusSupplier = createSupplier();
    }

    @After
    public void tearDown() {
        mActivityController.close();
    }

    @Test
    public void testRegistersObserverOnCreation() {
        verify(mActivityLifecycleDispatcher).register(mWindowFocusSupplier);
    }

    @Test
    public void testOnWindowFocusChanged_updatesValue() {
        mWindowFocusSupplier.onWindowFocusChanged(false);
        assertFalse(mWindowFocusSupplier.get());

        mWindowFocusSupplier.onWindowFocusChanged(true);
        assertTrue(mWindowFocusSupplier.get());
    }

    @Test
    public void testDestroy_unregistersObserver() {
        mWindowFocusSupplier.destroy();
        verify(mActivityLifecycleDispatcher).unregister(mWindowFocusSupplier);
    }

    @Test
    public void testInitialFocus_noActivityReference() {
        // The unstubbed WindowAndroid mock returns a null activity reference.
        assertFalse(mWindowFocusSupplier.get());
    }

    @Test
    public void testInitialFocus_clearedActivityReference() {
        doReturn(new WeakReference<Activity>(null)).when(mWindowAndroid).getActivity();
        assertFalse(createSupplier().get());
    }

    @Test
    public void testInitialFocus_activityWithoutWindowFocus() {
        mActivityController.windowFocusChanged(false);
        doReturn(new WeakReference<Activity>(mActivityController.get()))
                .when(mWindowAndroid)
                .getActivity();
        assertFalse(mActivityController.get().hasWindowFocus());

        assertFalse(createSupplier().get());
    }

    @Test
    public void testInitialFocus_activityWithWindowFocus() {
        mActivityController.windowFocusChanged(true);
        doReturn(new WeakReference<Activity>(mActivityController.get()))
                .when(mWindowAndroid)
                .getActivity();
        assertTrue(mActivityController.get().hasWindowFocus());

        assertTrue(createSupplier().get());
    }

    @Test
    public void testAddSyncObserver_notifiedOnFocusChange() {
        assertFalse(mWindowFocusSupplier.addSyncObserver(mObserver));
        assertEquals(1, mWindowFocusSupplier.getObserverCount());
        verify(mObserver, never()).onResult(anyBoolean());

        mWindowFocusSupplier.onWindowFocusChanged(true);
        verify(mObserver).onResult(true);

        mWindowFocusSupplier.onWindowFocusChanged(false);
        verify(mObserver).onResult(false);
    }

    @Test
    public void testAddObserver_notifyOnAddEmitsCurrentValue() {
        mWindowFocusSupplier.onWindowFocusChanged(true);

        assertTrue(mWindowFocusSupplier.addObserver(mObserver, NotifyBehavior.NOTIFY_ON_ADD));
        verify(mObserver).onResult(true);
        assertEquals(1, mWindowFocusSupplier.getObserverCount());
    }

    @Test
    public void testOnWindowFocusChanged_sameValueDoesNotNotify() {
        mWindowFocusSupplier.addSyncObserver(mObserver);
        mWindowFocusSupplier.onWindowFocusChanged(true);
        mWindowFocusSupplier.onWindowFocusChanged(true);

        // verify() implies exactly one emission despite the repeated identical value.
        verify(mObserver).onResult(true);
        assertTrue(mWindowFocusSupplier.get());
    }

    @Test
    public void testRemoveObserver_stopsNotifications() {
        mWindowFocusSupplier.addSyncObserver(mObserver);
        assertEquals(1, mWindowFocusSupplier.getObserverCount());

        mWindowFocusSupplier.removeObserver(mObserver);
        assertEquals(0, mWindowFocusSupplier.getObserverCount());

        mWindowFocusSupplier.onWindowFocusChanged(true);
        verify(mObserver, never()).onResult(anyBoolean());
        assertTrue(mWindowFocusSupplier.get());
    }

    private WindowFocusSupplier createSupplier() {
        return new WindowFocusSupplier(mActivityLifecycleDispatcher, mWindowAndroid);
    }
}
