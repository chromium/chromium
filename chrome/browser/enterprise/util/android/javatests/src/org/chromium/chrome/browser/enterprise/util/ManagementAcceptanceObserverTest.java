// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.enterprise.util;

import static org.junit.Assert.assertEquals;

import androidx.test.filters.SmallTest;

import org.junit.After;
import org.junit.Before;
import org.junit.BeforeClass;
import org.junit.Test;
import org.junit.runner.RunWith;

import org.chromium.base.ThreadUtils;
import org.chromium.base.test.util.Batch;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileManager;
import org.chromium.chrome.test.ChromeJUnit4ClassRunner;
import org.chromium.content_public.browser.test.NativeLibraryTestUtils;
import org.chromium.google_apis.gaia.GaiaId;

import java.util.ArrayList;
import java.util.List;

/** Instrumentation tests for {@link ManagementAcceptanceObserver} JNI glue. */
@RunWith(ChromeJUnit4ClassRunner.class)
@Batch(Batch.PER_CLASS)
public class ManagementAcceptanceObserverTest {
    private static final GaiaId GAIA_ID = new GaiaId("management_acceptance_observer_test_gaia_id");
    private static final GaiaId OTHER_GAIA_ID =
            new GaiaId("management_acceptance_observer_test_other_gaia_id");

    private Profile mProfile;

    @BeforeClass
    public static void setUpClass() {
        NativeLibraryTestUtils.loadNativeLibraryAndInitBrowserProcess();
    }

    @Before
    public void setUp() {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mProfile = ProfileManager.getLastUsedRegularProfile();
                    ManagedBrowserUtils.setUserAcceptedAccountManagement(mProfile, GAIA_ID, false);
                    ManagedBrowserUtils.setUserAcceptedAccountManagement(
                            mProfile, OTHER_GAIA_ID, false);
                });
    }

    @After
    public void tearDown() {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    ManagedBrowserUtils.setUserAcceptedAccountManagement(mProfile, GAIA_ID, false);
                    ManagedBrowserUtils.setUserAcceptedAccountManagement(
                            mProfile, OTHER_GAIA_ID, false);
                });
    }

    @Test
    @SmallTest
    public void notifiesWhenAcceptanceChangesAndStopsAfterDestroy() {
        List<Boolean> receivedValues = new ArrayList<>();

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    ManagementAcceptanceObserver observer =
                            new ManagementAcceptanceObserver(
                                    mProfile, GAIA_ID, receivedValues::add);

                    // Changes for another account must not notify.
                    ManagedBrowserUtils.setUserAcceptedAccountManagement(
                            mProfile, OTHER_GAIA_ID, true);

                    ManagedBrowserUtils.setUserAcceptedAccountManagement(mProfile, GAIA_ID, true);
                    ManagedBrowserUtils.setUserAcceptedAccountManagement(mProfile, GAIA_ID, false);

                    observer.destroy();

                    ManagedBrowserUtils.setUserAcceptedAccountManagement(mProfile, GAIA_ID, true);
                });

        assertEquals(List.of(true, false), receivedValues);
    }

    @Test
    @SmallTest
    public void destroyFromCallback_isSafe() {
        List<Boolean> receivedValues = new ArrayList<>();

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    ManagementAcceptanceObserver[] observerHolder =
                            new ManagementAcceptanceObserver[1];
                    observerHolder[0] =
                            new ManagementAcceptanceObserver(
                                    mProfile,
                                    GAIA_ID,
                                    accepted -> {
                                        receivedValues.add(accepted);
                                        if (accepted) {
                                            observerHolder[0].destroy();
                                        }
                                    });

                    ManagedBrowserUtils.setUserAcceptedAccountManagement(mProfile, GAIA_ID, true);
                    ManagedBrowserUtils.setUserAcceptedAccountManagement(mProfile, GAIA_ID, false);
                    ManagedBrowserUtils.setUserAcceptedAccountManagement(mProfile, GAIA_ID, true);
                });

        assertEquals(List.of(true), receivedValues);
    }
}
