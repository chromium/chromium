// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.base.supplier;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotSame;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertThrows;
import static org.junit.Assert.assertTrue;
import static org.robolectric.Shadows.shadowOf;

import android.os.Handler;
import android.os.Looper;

import org.junit.Assert;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.robolectric.shadows.ShadowLooper;

import org.chromium.base.Callback;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.RobolectricUtil;

import java.util.concurrent.atomic.AtomicBoolean;

/** Unit tests for {@link ObservableSupplierImpl}. */
@RunWith(BaseRobolectricTestRunner.class)
public class ObservableSupplierImplTest {
    private static final String TEST_STRING_1 = "Test";
    private static final String TEST_STRING_2 = "Test2";

    private final SettableNullableObservableSupplier<String> mSupplier =
            ObservableSuppliers.createNullable();

    private int mCallCount;
    private String mLastSuppliedString;

    @Test
    public void testObserverNotification_SetMultiple() {
        Callback<String> supplierObserver =
                result -> {
                    mCallCount++;
                    mLastSuppliedString = result;
                };

        mSupplier.addSyncObserverAndPostIfNonNull(supplierObserver);
        checkState(0, null, null, "before setting first string.");

        mSupplier.set(TEST_STRING_1);
        checkState(1, TEST_STRING_1, TEST_STRING_1, "after setting first string.");

        mSupplier.set(TEST_STRING_2);
        checkState(2, TEST_STRING_2, TEST_STRING_2, "after setting second string.");

        mSupplier.set(null);
        checkState(3, null, null, "after setting third string.");
    }

    @Test
    public void testAddObserver_ShouldNotifyOnAdd() {
        mSupplier.set(TEST_STRING_1);

        AtomicBoolean called = new AtomicBoolean(false);
        Callback<String> supplierObserver = ignored -> called.set(true);

        mSupplier.addSyncObserverAndPostIfNonNull(supplierObserver);
        RobolectricUtil.runAllBackgroundAndUi();
        assertTrue(called.get());
    }

    @Test
    public void testAddObserver_ShouldNotNotifyOnAdd() {
        mSupplier.set(TEST_STRING_1);

        AtomicBoolean called = new AtomicBoolean(false);
        Callback<String> supplierObserver = ignored -> called.set(true);

        mSupplier.addSyncObserver(supplierObserver);
        RobolectricUtil.runAllBackgroundAndUi();
        assertFalse(called.get());

        mSupplier.set(TEST_STRING_2);
        RobolectricUtil.runAllBackgroundAndUi();
        assertTrue(called.get());
    }

    @Test
    public void testAddObserver_ShouldOmitNullOnAdd() {
        AtomicBoolean called = new AtomicBoolean(false);
        Callback<String> supplierObserver = ignored -> called.set(true);

        mSupplier.addSyncObserverAndCallIfNonNull(supplierObserver);
        RobolectricUtil.runAllBackgroundAndUi();
        assertFalse(called.get());

        mSupplier.set(TEST_STRING_2);
        RobolectricUtil.runAllBackgroundAndUi();
        assertTrue(called.get());
    }

    @Test
    public void testAddObserver_ShouldPostOnAdd() {
        mSupplier.set(TEST_STRING_1);
        AtomicBoolean called = new AtomicBoolean(false);
        Callback<String> supplierObserver = ignored -> called.set(true);

        mSupplier.addSyncObserverAndPostIfNonNull(supplierObserver);
        RobolectricUtil.runAllBackgroundAndUi();
        assertTrue(called.get());
    }

    @Test
    public void testAddObserver_ShouldCallOnAdd() {
        mSupplier.set(TEST_STRING_1);
        AtomicBoolean called = new AtomicBoolean(false);
        Callback<String> supplierObserver = ignored -> called.set(true);

        mSupplier.addSyncObserverAndCallIfNonNull(supplierObserver); // !NotifyBehavior.POST_ON_ADD
        boolean idle = shadowOf(Looper.getMainLooper()).isIdle();
        assertTrue(idle);
    }

    @Test
    public void testAddObserver_ShouldCallOnChange() {
        mSupplier.set(TEST_STRING_1);
        AtomicBoolean called = new AtomicBoolean(false);
        Callback<String> supplierObserver = ignored -> called.set(true);

        mSupplier.addSyncObserver(supplierObserver); // !NotifyBehavior.POST_ON_CHANGE
        boolean idle = shadowOf(Looper.getMainLooper()).isIdle();
        assertTrue(idle);

        mSupplier.set(TEST_STRING_2);
        idle = shadowOf(Looper.getMainLooper()).isIdle();
        assertTrue(idle);
    }

    @Test
    public void testObserverNotification_SetSame() {
        Callback<String> supplierObserver =
                result -> {
                    mCallCount++;
                    mLastSuppliedString = result;
                };

        mSupplier.addSyncObserverAndPostIfNonNull(supplierObserver);
        checkState(0, null, null, "before setting first string.");

        mSupplier.set(TEST_STRING_1);
        checkState(1, TEST_STRING_1, TEST_STRING_1, "after setting first string.");

        mSupplier.set(TEST_STRING_1);
        checkState(1, TEST_STRING_1, TEST_STRING_1, "after resetting first string.");

        // Need to trick Java to not intern our new string.
        String anotherTestString1 = new String(new char[] {'T', 'e', 's', 't'});
        assertNotSame(TEST_STRING_1, anotherTestString1);
        mSupplier.set(anotherTestString1);
        // Don't use checkState, as the string arguments do not really make sense.
        assertEquals(
                "Incorrect call count after setting a different but equal string.", 1, mCallCount);
    }

    @Test
    public void testObserverNotification_RemoveObserver() {
        Callback<String> supplierObserver =
                result -> {
                    mCallCount++;
                    mLastSuppliedString = result;
                };

        mSupplier.addSyncObserverAndPostIfNonNull(supplierObserver);
        checkState(0, null, null, "before setting first string.");

        mSupplier.set(TEST_STRING_1);
        checkState(1, TEST_STRING_1, TEST_STRING_1, "after setting first string.");

        mSupplier.removeObserver(supplierObserver);

        mSupplier.set(TEST_STRING_2);
        checkState(1, TEST_STRING_1, TEST_STRING_2, "after setting second string.");
    }

    @Test
    public void testObserverNotification_RegisterObserverAfterSet() {
        Handler handler = new Handler();
        handler.post(
                () -> {
                    mSupplier.set(TEST_STRING_1);
                    checkState(0, null, TEST_STRING_1, "after setting first string.");

                    Callback<String> supplierObserver =
                            (String result) -> {
                                mCallCount++;
                                mLastSuppliedString = result;
                            };

                    mSupplier.addSyncObserverAndPostIfNonNull(supplierObserver);

                    checkState(0, null, TEST_STRING_1, "after setting observer.");
                });

        handler.post(() -> checkState(1, TEST_STRING_1, TEST_STRING_1, "in second message loop."));
    }

    @Test
    public void testObserverNotification_RegisterObserverAfterSetThenSetAgain() {
        Handler handler = new Handler();
        handler.post(
                () -> {
                    mSupplier.set(TEST_STRING_1);
                    checkState(0, null, TEST_STRING_1, "after setting first string.");

                    Callback<String> supplierObserver =
                            (String result) -> {
                                mCallCount++;
                                mLastSuppliedString = result;
                            };

                    mSupplier.addSyncObserverAndPostIfNonNull(supplierObserver);

                    checkState(0, null, TEST_STRING_1, "after setting observer.");

                    mSupplier.set(TEST_STRING_2);
                    checkState(1, TEST_STRING_2, TEST_STRING_2, "after setting second string.");
                });

        handler.post(() -> checkState(1, TEST_STRING_2, TEST_STRING_2, "in second message loop."));
    }

    @Test
    public void testObserverNotification_RegisterObserverAfterSetThenRemove() {
        Handler handler = new Handler();
        handler.post(
                () -> {
                    mSupplier.set(TEST_STRING_1);
                    checkState(0, null, TEST_STRING_1, "after setting first string.");

                    Callback<String> supplierObserver =
                            (String result) -> {
                                mCallCount++;
                                mLastSuppliedString = result;
                            };

                    mSupplier.addSyncObserverAndPostIfNonNull(supplierObserver);

                    checkState(0, null, TEST_STRING_1, "after setting observer.");

                    mSupplier.removeObserver(supplierObserver);
                });

        handler.post(() -> checkState(0, null, TEST_STRING_1, "in second message loop."));
    }

    @Test
    public void testObserverNotification_RemoveObserverInsideCallback() {
        Callback<String> supplierObserver =
                new Callback<>() {
                    @Override
                    public void onResult(String result) {
                        mCallCount++;
                        mLastSuppliedString = result;
                        mSupplier.removeObserver(this);
                    }
                };

        mSupplier.addSyncObserverAndPostIfNonNull(supplierObserver);
        checkState(0, null, null, "before setting first string.");

        mSupplier.set(TEST_STRING_1);
        checkState(1, TEST_STRING_1, TEST_STRING_1, "after setting first string.");

        mSupplier.set(TEST_STRING_2);
        checkState(1, TEST_STRING_1, TEST_STRING_2, "after setting second string.");
    }

    @Test
    public void testHasObservers() {
        Callback<String> observer1 = (ignored) -> {};
        Callback<String> observer2 = (ignored) -> {};

        assertFalse("No observers yet", mSupplier.hasObservers());

        mSupplier.addSyncObserverAndPostIfNonNull(observer1);
        assertTrue("Should have observer1", mSupplier.hasObservers());

        mSupplier.addSyncObserverAndPostIfNonNull(observer1);
        assertTrue("Adding observer1 twice shouldn't break anything", mSupplier.hasObservers());

        mSupplier.removeObserver(observer1);
        assertFalse(
                "observer1 should be entirely removed with one remove", mSupplier.hasObservers());

        mSupplier.addSyncObserverAndPostIfNonNull(observer1);
        mSupplier.addSyncObserverAndPostIfNonNull(observer2);
        assertTrue("Should have multiple observers", mSupplier.hasObservers());

        mSupplier.removeObserver(observer1);
        assertTrue("Should still have observer2", mSupplier.hasObservers());

        mSupplier.removeObserver(observer1);
        assertTrue("Removing observer1 twice shouldn't break anything", mSupplier.hasObservers());

        mSupplier.removeObserver(observer2);
        assertFalse("Both observers should be gone", mSupplier.hasObservers());
    }

    @Test
    public void testAddSyncObserverAndCall_NullValue() {
        AtomicBoolean calledWithNull = new AtomicBoolean(false);
        mSupplier.addSyncObserverAndCall(
                (result) -> {
                    if (result == null) {
                        calledWithNull.set(true);
                    }
                });
        assertTrue(
                "addSyncObserverAndCall should notify observer even if value is null",
                calledWithNull.get());
    }

    @Test
    public void testAddSyncObserverAndPost_NullValue() {
        AtomicBoolean calledWithNull = new AtomicBoolean(false);
        mSupplier.addSyncObserverAndPost(
                (result) -> {
                    if (result == null) {
                        calledWithNull.set(true);
                    }
                });
        assertFalse("addSyncObserverAndPost should not notify synchronously", calledWithNull.get());
        ShadowLooper.idleMainLooper();
        assertTrue(
                "addSyncObserverAndPost should notify observer after main looper idles even if"
                        + " value is null",
                calledWithNull.get());
    }

    @Test
    public void testMonotonicNonNull() {
        SettableMonotonicObservableSupplier<String> supplier =
                ObservableSuppliers.createMonotonic();
        assertThrows(AssertionError.class, () -> supplier.set(null));
        assertThrows(AssertionError.class, () -> supplier.asNonNull());
        supplier.set("some value");
        assertEquals("some value", supplier.asNonNull().get());
    }

    @Test
    public void testDestroy() {
        mSupplier.set("foo");
        mSupplier.addSyncObserver(Assert::fail);
        mSupplier.destroy();
        assertFalse(mSupplier.hasObservers());
        assertNull(mSupplier.get());
        // set() should be ignored.
        mSupplier.set("bar");
        assertNull(mSupplier.get());
    }

    @Test
    public void testUpcast_Nullable() {
        SettableNullableObservableSupplier<String> stringSupplier =
                ObservableSuppliers.createNullable();
        NullableObservableSupplier<CharSequence> charSequenceSupplier =
                SupplierUtils.upcast(stringSupplier, CharSequence.class);

        assertEquals(stringSupplier, charSequenceSupplier);

        stringSupplier.set("foo");
        assertEquals("foo", charSequenceSupplier.get());

        stringSupplier.set(null);
        assertNull(charSequenceSupplier.get());
    }

    @Test
    public void testUpcast_Monotonic() {
        SettableMonotonicObservableSupplier<String> stringSupplier =
                ObservableSuppliers.createMonotonic();
        MonotonicObservableSupplier<CharSequence> charSequenceSupplier =
                SupplierUtils.upcast(stringSupplier, CharSequence.class);

        assertEquals(stringSupplier, charSequenceSupplier);

        stringSupplier.set("foo");
        assertEquals("foo", charSequenceSupplier.get());
    }

    @Test
    public void testUpcast_NonNull() {
        SettableNonNullObservableSupplier<String> stringSupplier =
                ObservableSuppliers.createNonNull("initial");
        NonNullObservableSupplier<CharSequence> charSequenceSupplier =
                SupplierUtils.upcast(stringSupplier, CharSequence.class);

        assertEquals(stringSupplier, charSequenceSupplier);
        assertEquals("initial", charSequenceSupplier.get());

        stringSupplier.set("foo");
        assertEquals("foo", charSequenceSupplier.get());
    }

    @Test
    public void testAllowsSetToNull() {
        assertTrue(
                BaseObservableSupplierImpl.allowsSetToNull(ObservableSuppliers.createNullable()));
        assertTrue(
                BaseObservableSupplierImpl.allowsSetToNull(
                        ObservableSuppliers.createNullable("initial")));
        assertFalse(
                BaseObservableSupplierImpl.allowsSetToNull(ObservableSuppliers.createMonotonic()));
        assertFalse(
                BaseObservableSupplierImpl.allowsSetToNull(
                        ObservableSuppliers.createMonotonic("initial")));
        assertFalse(
                BaseObservableSupplierImpl.allowsSetToNull(
                        ObservableSuppliers.createNonNull("initial")));
        assertFalse(BaseObservableSupplierImpl.allowsSetToNull(ObservableSuppliers.alwaysNull()));
    }

    @Test
    public void testContravariantObserver_BaseClassAndInterfaceCallbacks() {
        SettableNullableObservableSupplier<String> stringSupplier =
                ObservableSuppliers.createNullable();
        SettableMonotonicObservableSupplier<StringBuilder> stringBuilderSupplier =
                ObservableSuppliers.createMonotonic();
        SettableNonNullObservableSupplier<Integer> intSupplier =
                ObservableSuppliers.createNonNull(0);

        Callback<CharSequence> charSequenceObserver =
                seq -> mLastSuppliedString = seq != null ? seq.toString() : null;
        Callback<Number> numberObserver = num -> mCallCount += num.intValue();

        stringSupplier.addSyncObserver(charSequenceObserver);
        stringBuilderSupplier.addSyncObserver(charSequenceObserver);
        intSupplier.addSyncObserver(numberObserver);

        stringSupplier.set("hello");
        assertEquals("hello", mLastSuppliedString);

        stringBuilderSupplier.set(new StringBuilder("world"));
        assertEquals("world", mLastSuppliedString);

        intSupplier.set(42);
        assertEquals(42, mCallCount);

        stringSupplier.removeObserver(charSequenceObserver);
        stringBuilderSupplier.removeObserver(charSequenceObserver);
        intSupplier.removeObserver(numberObserver);

        assertFalse(stringSupplier.hasObservers());
        assertFalse(stringBuilderSupplier.hasObservers());
        assertFalse(intSupplier.hasObservers());
    }

    private void checkState(
            int expectedCallCount,
            String expectedLastSuppliedString,
            String expectedStringFromGet,
            String assertDescription) {
        assertEquals("Incorrect call count " + assertDescription, expectedCallCount, mCallCount);
        assertEquals(
                "Incorrect last supplied string " + assertDescription,
                expectedLastSuppliedString,
                mLastSuppliedString);
        assertEquals(
                "Incorrect #get() " + assertDescription, expectedStringFromGet, mSupplier.get());
    }
}
