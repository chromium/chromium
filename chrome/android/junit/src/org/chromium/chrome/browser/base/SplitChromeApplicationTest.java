// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.base;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertSame;

import android.os.Bundle;
import android.os.Parcel;
import android.os.Parcelable;

import org.junit.Test;
import org.junit.runner.RunWith;

import org.chromium.base.test.BaseRobolectricTestRunner;

/** Unit tests for {@link SplitChromeApplication}. */
@RunWith(BaseRobolectricTestRunner.class)
public class SplitChromeApplicationTest {
    private static final String SAVED_STATE_REGISTRY_KEY =
            "androidx.lifecycle.BundlableSavedStateRegistry.key";
    private static final String VIEW_HIERARCHY_STATE_KEY = "android:viewHierarchyState";

    public static class TestParcelable implements Parcelable {
        final String mValue;

        TestParcelable(String value) {
            mValue = value;
        }

        @Override
        public int describeContents() {
            return 0;
        }

        @Override
        public void writeToParcel(Parcel dest, int flags) {
            dest.writeString(mValue);
        }

        public static final Creator<TestParcelable> CREATOR =
                new Creator<>() {
                    @Override
                    public TestParcelable createFromParcel(Parcel in) {
                        return new TestParcelable(in.readString());
                    }

                    @Override
                    public TestParcelable[] newArray(int size) {
                        return new TestParcelable[size];
                    }
                };
    }

    private static Bundle parcelRoundTrip(Bundle source) {
        Parcel parcel = Parcel.obtain();
        try {
            source.writeToParcel(parcel, 0);
            parcel.setDataPosition(0);
            return Bundle.CREATOR.createFromParcel(parcel);
        } finally {
            parcel.recycle();
        }
    }

    private static ClassLoader createBlockingClassLoader(Class<?> blockedClass) {
        return new ClassLoader(SplitChromeApplicationTest.class.getClassLoader()) {
            @Override
            protected Class<?> loadClass(String name, boolean resolve)
                    throws ClassNotFoundException {
                if (name.equals(blockedClass.getName())) {
                    throw new ClassNotFoundException(name);
                }
                return super.loadClass(name, resolve);
            }
        };
    }

    @Test
    public void testPrepareSavedInstanceState_setsClassLoadersAndInflatesNestedBundles() {
        Bundle nested = new Bundle();
        nested.putParcelable("item", new TestParcelable("value"));
        Bundle registry = new Bundle();
        registry.putBundle("nested", nested);

        Bundle root = new Bundle();
        root.putBundle(VIEW_HIERARCHY_STATE_KEY, new Bundle());
        root.putBundle(SAVED_STATE_REGISTRY_KEY, registry);

        Bundle parceled = parcelRoundTrip(root);
        ClassLoader splitClassLoader = TestParcelable.class.getClassLoader();
        SplitChromeApplication.prepareSavedInstanceState(parceled, splitClassLoader);

        assertSame(splitClassLoader, parceled.getClassLoader());
        assertSame(splitClassLoader, parceled.getBundle(VIEW_HIERARCHY_STATE_KEY).getClassLoader());

        Bundle restoredNested = parceled.getBundle(SAVED_STATE_REGISTRY_KEY).getBundle("nested");
        assertNotNull(restoredNested);
        assertSame(splitClassLoader, restoredNested.getClassLoader());
        // Override ClassLoader to verify the Parcelable was already eagerly unmarshalled.
        restoredNested.setClassLoader(new ClassLoader(null) {});
        TestParcelable restored = (TestParcelable) restoredNested.get("item");
        assertNotNull(restored);
        assertEquals("value", restored.mValue);
    }

    @Test
    public void testPrepareSavedInstanceState_ignoresUnmarshallingErrors() {
        Bundle failingChild = new Bundle();
        failingChild.putParcelable("bad", new TestParcelable("unreadable"));
        Bundle validChild = new Bundle();
        validChild.putString("good", "ok");

        Bundle registry = new Bundle();
        registry.putBundle("failing", failingChild);
        registry.putBundle("valid", validChild);

        Bundle root = new Bundle();
        root.putBundle(SAVED_STATE_REGISTRY_KEY, registry);

        Bundle parceled = parcelRoundTrip(root);
        ClassLoader blockingClassLoader = createBlockingClassLoader(TestParcelable.class);
        SplitChromeApplication.prepareSavedInstanceState(parceled, blockingClassLoader);

        Bundle restoredRegistry = parceled.getBundle(SAVED_STATE_REGISTRY_KEY);
        assertNotNull(restoredRegistry);

        Bundle restoredValid = restoredRegistry.getBundle("valid");
        assertNotNull(restoredValid);
        assertSame(blockingClassLoader, restoredValid.getClassLoader());
        assertEquals("ok", restoredValid.getString("good"));
    }
}
