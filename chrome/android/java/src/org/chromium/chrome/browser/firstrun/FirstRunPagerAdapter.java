// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.firstrun;

import static org.chromium.build.NullUtil.assertNonNull;

import android.util.SparseArray;

import androidx.fragment.app.Fragment;
import androidx.fragment.app.FragmentActivity;
import androidx.viewpager2.adapter.FragmentStateAdapter;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;

import java.lang.ref.WeakReference;
import java.util.List;

/** Adapter used to provide First Run pages to the FirstRunActivity ViewPager. */
@NullMarked
class FirstRunPagerAdapter extends FragmentStateAdapter {
    private final List<FirstRunPage> mPages;

    // FirstRunActivity resets ViewPager2 to OFFSCREEN_PAGE_LIMIT_DEFAULT once native loads, so
    // hold weak references to avoid retaining recycled fragments.
    private final SparseArray<WeakReference<Fragment>> mFragments = new SparseArray<>();

    public FirstRunPagerAdapter(FragmentActivity activity, List<FirstRunPage> pages) {
        super(activity);
        assert pages != null;
        assert !pages.isEmpty();
        mPages = pages;
    }

    /**
     * Returns the FirstRunFragment at the passed-in position, or null if the fragment is not
     * currently added (e.g. not yet instantiated or already recycled).
     */
    public @Nullable FirstRunFragment getFirstRunFragment(int position) {
        WeakReference<Fragment> ref = mFragments.get(position);
        Fragment fragment = ref != null ? ref.get() : null;
        // Check isAdded() because a removed fragment may not be GC'd yet, and a newly created one
        // may not have been added yet.
        return (fragment != null && fragment.isAdded()) ? (FirstRunFragment) fragment : null;
    }

    @Override
    public Fragment createFragment(int position) {
        assert position >= 0 && position < mPages.size();
        Fragment fragment = assertNonNull(mPages.get(position).instantiateFragment());
        mFragments.put(position, new WeakReference<>(fragment));
        return fragment;
    }

    @Override
    public int getItemCount() {
        return mPages.size();
    }
}
