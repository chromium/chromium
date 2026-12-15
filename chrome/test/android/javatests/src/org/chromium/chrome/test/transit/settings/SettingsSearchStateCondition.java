// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.test.transit.settings;

import static org.chromium.build.NullUtil.assertNonNull;

import androidx.fragment.app.Fragment;

import org.chromium.base.test.transit.ConditionStatus;
import org.chromium.base.test.transit.UiThreadCondition;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.settings.search.EmptyFragment;
import org.chromium.chrome.browser.settings.search.SearchResultsPreferenceFragment;
import org.chromium.chrome.browser.settings.search.SettingsSearchCoordinator;

import java.util.function.Supplier;

/** Checks that {@link SettingsSearchCoordinator} is settled in the expected fragment state. */
@NullMarked
public class SettingsSearchStateCondition extends UiThreadCondition {
    private final Supplier<@Nullable SettingsSearchCoordinator> mCoordinatorSupplier;
    private final int mExpectedState;

    public SettingsSearchStateCondition(
            Supplier<@Nullable SettingsSearchCoordinator> coordinatorSupplier, int expectedState) {
        mCoordinatorSupplier = dependOnSupplier(coordinatorSupplier, "SettingsSearchCoordinator");
        mExpectedState = expectedState;
    }

    public SettingsSearchStateCondition(SettingsSearchCoordinator coordinator, int expectedState) {
        mCoordinatorSupplier = () -> coordinator;
        mExpectedState = expectedState;
    }

    @Override
    protected ConditionStatus checkWithSuppliers() {
        SettingsSearchCoordinator coordinator = assertNonNull(mCoordinatorSupplier.get());
        int actualState = coordinator.getFragmentStateForTesting();
        String expectedName = getStateName(mExpectedState);
        String actualName = getStateName(actualState);
        boolean settled = true;
        if (actualState == mExpectedState) {
            settled =
                    switch (mExpectedState) {
                        case SettingsSearchCoordinator.FS_SETTINGS ->
                                coordinator.isSearchBoxReadyForTesting();
                        case SettingsSearchCoordinator.FS_SEARCH ->
                                coordinator.isDetailPaneOpenForTesting()
                                        && isSearchDetailFragment(
                                                coordinator.getDetailFragmentForTesting());
                        default -> true;
                    };
            if (!settled) {
                actualName += " (transitioning)";
            }
        }
        return whether(
                actualState == mExpectedState && settled,
                "Expected: %s; Actual: %s",
                expectedName,
                actualName);
    }

    @Override
    public String buildDescription() {
        return "SettingsSearchCoordinator is " + getStateName(mExpectedState);
    }

    private static boolean isSearchDetailFragment(@Nullable Fragment fragment) {
        return (fragment instanceof EmptyFragment
                        || fragment instanceof SearchResultsPreferenceFragment)
                && fragment.isResumed()
                && fragment.isVisible();
    }

    private static String getStateName(int state) {
        return switch (state) {
            case SettingsSearchCoordinator.FS_SETTINGS -> "FS_SETTINGS";
            case SettingsSearchCoordinator.FS_SEARCH -> "FS_SEARCH";
            case SettingsSearchCoordinator.FS_RESULTS -> "FS_RESULTS";
            default -> "UNKNOWN(" + state + ")";
        };
    }
}
