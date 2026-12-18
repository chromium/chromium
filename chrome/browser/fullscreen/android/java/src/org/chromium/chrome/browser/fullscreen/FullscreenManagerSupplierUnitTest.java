// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.fullscreen;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertNull;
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
import org.robolectric.annotation.Config;

import org.chromium.base.Callback;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.SettableMonotonicObservableSupplier;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.build.annotations.Nullable;
import org.chromium.ui.base.WindowAndroid;

/** Unit tests for {@link FullscreenManagerSupplier}. */
@RunWith(BaseRobolectricTestRunner.class)
@Config(manifest = Config.NONE)
public class FullscreenManagerSupplierUnitTest {
    @Rule
    public final MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Mock private FullscreenManager mManager;
    @Mock private Callback<@Nullable FullscreenManager> mObserver;

    private WindowAndroid mWindowAndroid;
    private final SettableMonotonicObservableSupplier<FullscreenManager> mSupplier =
            ObservableSuppliers.createMonotonic();

    @Before
    public void setUp() {
        Activity activity = Robolectric.buildActivity(Activity.class).create().get();
        mWindowAndroid = new WindowAndroid(activity, /* occlusionTrackingAllowed= */ false);
    }

    @After
    public void tearDown() {
        mWindowAndroid.destroy();
    }

    @Test
    public void testNullWindow() {
        assertNull(FullscreenManagerSupplier.from(null));
        assertNull(FullscreenManagerSupplier.getValueOrNullFrom(null));
    }

    @Test
    public void testNothingAttached() {
        assertNull(FullscreenManagerSupplier.from(mWindowAndroid));
        assertNull(FullscreenManagerSupplier.getValueOrNullFrom(mWindowAndroid));
    }

    @Test
    public void testAttach() {
        FullscreenManagerSupplier.attach(mWindowAndroid.getUnownedUserDataHost(), mSupplier);
        // Attached, but the manager has not been created yet.
        assertNull(FullscreenManagerSupplier.getValueOrNullFrom(mWindowAndroid));
        FullscreenManagerSupplier.from(mWindowAndroid).addSyncObserver(mObserver);

        mSupplier.set(mManager);

        verify(mObserver).onResult(mManager);
        assertEquals(mManager, FullscreenManagerSupplier.getValueOrNullFrom(mWindowAndroid));
    }

    @Test
    public void testDestroy() {
        mSupplier.set(mManager);
        FullscreenManagerSupplier.attach(mWindowAndroid.getUnownedUserDataHost(), mSupplier);

        FullscreenManagerSupplier.destroy(mSupplier);

        assertNull(FullscreenManagerSupplier.from(mWindowAndroid));
    }
}
