// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.firstrun;

import static org.junit.Assert.assertNotSame;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertSame;

import androidx.fragment.app.Fragment;
import androidx.fragment.app.FragmentActivity;
import androidx.fragment.app.FragmentManager;

import org.junit.Test;
import org.junit.runner.RunWith;
import org.robolectric.Robolectric;
import org.robolectric.android.controller.ActivityController;

import org.chromium.base.test.BaseRobolectricTestRunner;

import java.util.List;

/** Robolectric tests for {@link FirstRunPagerAdapter}. */
@RunWith(BaseRobolectricTestRunner.class)
public class FirstRunPagerAdapterTest {
    /** Minimal {@link FirstRunFragment} with a public no-arg constructor for instantiation. */
    public static class TestFirstRunFragment extends Fragment implements FirstRunFragment {
        @Override
        public void setInitialA11yFocus() {}
    }

    @Test
    public void testGetFirstRunFragmentTracksAddedState() {
        try (ActivityController<FragmentActivity> controller =
                Robolectric.buildActivity(FragmentActivity.class).setup()) {
            FragmentActivity activity = controller.get();
            FragmentManager fragmentManager = activity.getSupportFragmentManager();
            List<FirstRunPage> pages =
                    List.of(new FirstRunPage<>(TestFirstRunFragment.class, () -> true));
            FirstRunPagerAdapter adapter = new FirstRunPagerAdapter(activity, pages);

            assertNull(adapter.getFirstRunFragment(0));

            Fragment first = adapter.createFragment(0);
            assertNull(adapter.getFirstRunFragment(0));

            fragmentManager.beginTransaction().add(first, "f0").commitNow();
            assertSame(first, adapter.getFirstRunFragment(0));

            // Keep a strong reference to `first` (checked via assertNotSame below) so this verifies
            // removal is detected without waiting for GC.
            fragmentManager.beginTransaction().remove(first).commitNow();
            assertNull(adapter.getFirstRunFragment(0));

            Fragment second = adapter.createFragment(0);
            assertNotSame(first, second);
            assertNull(adapter.getFirstRunFragment(0));

            fragmentManager.beginTransaction().add(second, "f0").commitNow();
            assertSame(second, adapter.getFirstRunFragment(0));
        }
    }
}
