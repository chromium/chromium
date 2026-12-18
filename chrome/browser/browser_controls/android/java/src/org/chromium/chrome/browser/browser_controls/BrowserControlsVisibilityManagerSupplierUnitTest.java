// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.browser_controls;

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

/** Unit tests for {@link BrowserControlsVisibilityManagerSupplier}. */
@RunWith(BaseRobolectricTestRunner.class)
@Config(manifest = Config.NONE)
public class BrowserControlsVisibilityManagerSupplierUnitTest {
    @Rule
    public final MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Mock private BrowserControlsVisibilityManager mManager;
    @Mock private Callback<@Nullable BrowserControlsVisibilityManager> mObserver;

    private WindowAndroid mWindowAndroid;
    private final SettableMonotonicObservableSupplier<BrowserControlsVisibilityManager> mSupplier =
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
        assertNull(BrowserControlsVisibilityManagerSupplier.from(null));
        assertNull(BrowserControlsVisibilityManagerSupplier.getValueOrNullFrom(null));
    }

    @Test
    public void testNothingAttached() {
        assertNull(BrowserControlsVisibilityManagerSupplier.from(mWindowAndroid));
        assertNull(BrowserControlsVisibilityManagerSupplier.getValueOrNullFrom(mWindowAndroid));
    }

    @Test
    public void testAttach() {
        BrowserControlsVisibilityManagerSupplier.attach(
                mWindowAndroid.getUnownedUserDataHost(), mSupplier);
        // Attached, but the manager has not been created yet.
        assertNull(BrowserControlsVisibilityManagerSupplier.getValueOrNullFrom(mWindowAndroid));
        BrowserControlsVisibilityManagerSupplier.from(mWindowAndroid).addSyncObserver(mObserver);

        mSupplier.set(mManager);

        verify(mObserver).onResult(mManager);
        assertEquals(
                mManager,
                BrowserControlsVisibilityManagerSupplier.getValueOrNullFrom(mWindowAndroid));
    }

    @Test
    public void testDestroy() {
        mSupplier.set(mManager);
        BrowserControlsVisibilityManagerSupplier.attach(
                mWindowAndroid.getUnownedUserDataHost(), mSupplier);

        BrowserControlsVisibilityManagerSupplier.destroy(mSupplier);

        assertNull(BrowserControlsVisibilityManagerSupplier.from(mWindowAndroid));
    }
}
