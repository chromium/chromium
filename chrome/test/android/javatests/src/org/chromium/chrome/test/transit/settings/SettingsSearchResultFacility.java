// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.test.transit.settings;

import static org.chromium.build.NullUtil.assertNonNull;

import androidx.fragment.app.Fragment;

import org.chromium.base.test.transit.ActivityElement;
import org.chromium.base.test.transit.Facility;
import org.chromium.base.test.transit.FragmentElement;
import org.chromium.base.test.transit.Station;
import org.chromium.build.annotations.MonotonicNonNull;
import org.chromium.build.annotations.NullMarked;
import org.chromium.chrome.browser.ChromeBaseAppCompatActivity;
import org.chromium.chrome.browser.settings.search.SettingsSearchCoordinator;

/**
 * Public Transit Facility representing a settings fragment opened from a Settings Search result.
 *
 * @param <FragmentT> the type of settings fragment opened from the result
 */
@NullMarked
public class SettingsSearchResultFacility<FragmentT extends Fragment>
        extends Facility<Station<? extends ChromeBaseAppCompatActivity>> {
    private final Class<FragmentT> mFragmentClass;
    private final SettingsSearchCoordinator mCoordinator;

    public @MonotonicNonNull FragmentElement<FragmentT, ?> fragmentElement;

    SettingsSearchResultFacility(
            Class<FragmentT> fragmentClass, SettingsSearchCoordinator coordinator) {
        mFragmentClass = fragmentClass;
        mCoordinator = coordinator;
    }

    @Override
    public void declareExtraElements() {
        fragmentElement =
                declareElement(
                        createFragmentElement(
                                mFragmentClass, assertNonNull(mHostStation.getActivityElement())));
        declareEnterCondition(
                new SettingsSearchStateCondition(
                        mCoordinator, SettingsSearchCoordinator.FS_RESULTS));
    }

    /** Navigates back from the opened setting fragment to the Settings Search results. */
    public SettingsSearchFacility pressBackToSearch() {
        SettingsSearchFacility search = new SettingsSearchFacility(mCoordinator);
        search.setParent(assertNonNull(getParent()));
        return pressBackTo().replaceFacility(search);
    }

    private static <F extends Fragment, ActivityT extends ChromeBaseAppCompatActivity>
            FragmentElement<F, ActivityT> createFragmentElement(
                    Class<F> fragmentClass, ActivityElement<ActivityT> activityElement) {
        return new FragmentElement<>(fragmentClass, activityElement);
    }
}
