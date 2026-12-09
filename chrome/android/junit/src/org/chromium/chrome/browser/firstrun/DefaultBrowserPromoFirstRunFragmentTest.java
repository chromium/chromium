// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.firstrun;

import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import android.app.Activity;
import android.os.Bundle;

import androidx.annotation.NonNull;
import androidx.fragment.app.Fragment;
import androidx.fragment.app.FragmentFactory;
import androidx.fragment.app.testing.FragmentScenario;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;

import org.chromium.base.supplier.OneshotSupplierImpl;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.feature_engagement.TrackerFactory;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileProvider;
import org.chromium.chrome.browser.ui.default_browser_promo.DefaultBrowserPromoUtils;
import org.chromium.chrome.browser.ui.default_browser_promo.DefaultBrowserPromoUtils.DefaultBrowserPromoEntryPoint;
import org.chromium.components.feature_engagement.Tracker;
import org.chromium.ui.base.WindowAndroid;

/** Robolectric tests for {@link DefaultBrowserPromoFirstRunFragment}. */
@RunWith(BaseRobolectricTestRunner.class)
public class DefaultBrowserPromoFirstRunFragmentTest {

    /**
     * Custom version of the fragment to allow manual injection of the delegate since we aren't
     * running inside a real FirstRunActivity.
     */
    public static class CustomDefaultBrowserPromoFirstRunFragment
            extends DefaultBrowserPromoFirstRunFragment {
        private FirstRunPageDelegate mFirstRunPageDelegate;

        @Override
        public FirstRunPageDelegate getPageDelegate() {
            return mFirstRunPageDelegate;
        }

        void setPageDelegate(FirstRunPageDelegate delegate) {
            mFirstRunPageDelegate = delegate;
        }
    }

    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private FirstRunPageDelegate mMockDelegate;
    @Mock private DefaultBrowserPromoUtils mMockUtils;
    @Mock private ProfileProvider mMockProfileProvider;
    @Mock private Profile mMockProfile;
    @Mock private Tracker mMockTracker;
    @Mock private WindowAndroid mMockWindow;

    private FragmentScenario<CustomDefaultBrowserPromoFirstRunFragment> mScenario;

    @Before
    public void setUp() {
        DefaultBrowserPromoUtils.setInstanceForTesting(mMockUtils);

        OneshotSupplierImpl<ProfileProvider> profileSupplier = new OneshotSupplierImpl<>();
        profileSupplier.set(mMockProfileProvider);

        when(mMockProfileProvider.getOriginalProfile()).thenReturn(mMockProfile);
        when(mMockDelegate.getProfileProviderSupplier()).thenReturn(profileSupplier);
        when(mMockDelegate.getWindowAndroid()).thenReturn(mMockWindow);
        TrackerFactory.setTrackerForTests(mMockTracker);
    }

    @After
    public void tearDown() {
        if (mScenario != null) {
            mScenario.close();
        }
    }

    private void launchFragment() {
        // LaunchInContainer creates a minimal activity and attaches our fragment to it and
        // moves the fragment through all the lifecycles (onAttach -> onCreate -> onCreateView ->
        // onResume).
        mScenario =
                FragmentScenario.launchInContainer(
                        CustomDefaultBrowserPromoFirstRunFragment.class,
                        Bundle.EMPTY,
                        R.style.Theme_MaterialComponents,
                        new FragmentFactory() {
                            @NonNull
                            @Override
                            public Fragment instantiate(
                                    @NonNull ClassLoader classLoader, @NonNull String className) {
                                CustomDefaultBrowserPromoFirstRunFragment fragment =
                                        new CustomDefaultBrowserPromoFirstRunFragment();
                                // setPageDelegate before onResume is called to avoid
                                // NullPointerErrors.
                                fragment.setPageDelegate(mMockDelegate);
                                return fragment;
                            }
                        });
    }

    @Test
    public void testOnResume_TriggersRMDOnceThenAdvancesToNextPage() {
        when(mMockUtils.prepareLaunchPromoIfNeeded(
                        any(),
                        eq(mMockWindow),
                        eq(mMockTracker),
                        eq(DefaultBrowserPromoEntryPoint.FRE)))
                .thenReturn(true);

        when(mMockDelegate.getPromoRoleManagerDialogTriggered())
                // For the first onResume (RMD direct invocation).
                .thenReturn(false)
                // Inside triggerRoleManagerDialog called from that onResume call.
                .thenReturn(false)
                // For the second onResume when the RMD is dismissed.
                .thenReturn(true);

        launchFragment();

        mScenario.onFragment(
                fragment -> {
                    Activity activity = fragment.getActivity();

                    // Verify RMD was triggered.
                    verify(mMockUtils, times(1))
                            .prepareLaunchPromoIfNeeded(
                                    activity,
                                    mMockWindow,
                                    mMockTracker,
                                    DefaultBrowserPromoEntryPoint.FRE);

                    // Verify we haven't advanced yet.
                    verify(mMockDelegate, never()).advanceToNextPage();

                    // Second onResume: Simulate the user returning from the Role Manager Dialog.
                    fragment.onResume();

                    // Verify that because mDialogHasTriggered is now true, we now advance.
                    verify(mMockDelegate, times(1)).advanceToNextPage();
                });
    }

    @Test(expected = AssertionError.class)
    public void testOnResume_RmdNotTriggered_ThrowsAssertionError() {
        // Set didTrigger to false.
        when(mMockUtils.prepareLaunchPromoIfNeeded(
                        any(),
                        eq(mMockWindow),
                        eq(mMockTracker),
                        eq(DefaultBrowserPromoEntryPoint.FRE)))
                .thenReturn(false);

        // This call will hit 'assert false' and throw an AssertionError.
        launchFragment();
    }
}
