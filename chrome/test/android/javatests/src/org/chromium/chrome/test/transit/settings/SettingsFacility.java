// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.test.transit.settings;

import static androidx.test.espresso.matcher.ViewMatchers.isDescendantOfA;
import static androidx.test.espresso.matcher.ViewMatchers.withId;

import static org.hamcrest.Matchers.allOf;

import static org.chromium.base.test.transit.Condition.awaiting;
import static org.chromium.base.test.transit.Condition.fulfilled;
import static org.chromium.build.NullUtil.assertNonNull;

import android.view.View;

import androidx.preference.Preference;

import com.google.errorprone.annotations.CheckReturnValue;

import org.hamcrest.Matcher;

import org.chromium.base.test.transit.ActivityElement;
import org.chromium.base.test.transit.ConditionStatusWithResult;
import org.chromium.base.test.transit.DisplayedCondition;
import org.chromium.base.test.transit.Element;
import org.chromium.base.test.transit.Facility;
import org.chromium.base.test.transit.FragmentElement;
import org.chromium.base.test.transit.Outcome;
import org.chromium.base.test.transit.RootSpec;
import org.chromium.base.test.transit.SimpleConditions;
import org.chromium.base.test.transit.Station;
import org.chromium.base.test.transit.TripBuilder;
import org.chromium.base.test.transit.ViewElement;
import org.chromium.build.annotations.MonotonicNonNull;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.ChromeBaseAppCompatActivity;
import org.chromium.chrome.browser.ChromeTabbedActivity;
import org.chromium.chrome.browser.settings.ChromeBaseSettingsFragment;
import org.chromium.chrome.browser.settings.MainSettings;
import org.chromium.chrome.browser.settings.SettingsActivity;
import org.chromium.chrome.browser.settings.SettingsHostFragment;
import org.chromium.chrome.browser.settings.SettingsInTab;
import org.chromium.chrome.browser.settings.search.SettingsSearchCoordinator;
import org.chromium.chrome.test.transit.ChromeTriggers;
import org.chromium.chrome.test.transit.SoftKeyboardFacility;

/**
 * The contents of a Settings screen: a {@link ChromeBaseSettingsFragment} and the search box.
 *
 * <p>Hosted on a {@link SettingsPageStation} when Settings opens in a tab, or on a {@link
 * SettingsStation} when Settings opens in a standalone Activity. Use {@link #showing(Class)} as the
 * {@link Outcome} to open browser-initiated Settings and {@link #closeTo()} to close it. Use {@link
 * #getHostStation()} for host-level operations such as {@code
 * TransitAsserts.assertFinalDestination(settings.getHostStation(), settings)} or {@link
 * Station#getActivity()}.
 *
 * @param <FragmentT> type of ChromeBaseSettingsFragment shown in this screen
 */
@NullMarked
public class SettingsFacility<FragmentT extends ChromeBaseSettingsFragment>
        extends Facility<Station<? extends ChromeBaseAppCompatActivity>> {
    private final Class<FragmentT> mFragmentClass;

    public @MonotonicNonNull FragmentElement<FragmentT, ?> fragmentElement;
    public @Nullable ViewElement<View> searchBoxElement;
    public @Nullable Element<SettingsSearchCoordinator> searchCoordinatorElement;

    public SettingsFacility(Class<FragmentT> fragmentClass) {
        mFragmentClass = fragmentClass;
    }

    /**
     * Outcome: browser-initiated Settings is open showing {@code fragmentClass}, in a new {@link
     * SettingsPageStation} tab in the current window when Settings opens in a tab, or in a {@link
     * SettingsStation} otherwise.
     *
     * <p>Standalone tests using {@code SettingsTestRule} or {@code SettingsActivityTestRule} launch
     * {@code SettingsActivity} / {@code SettingsInTabTestActivity} rather than a browser tab, so
     * they should enter {@link SettingsStation} explicitly with a {@link SettingsFacility}.
     */
    public static <FragmentT extends ChromeBaseSettingsFragment>
            Outcome<SettingsFacility<FragmentT>> showing(Class<FragmentT> fragmentClass) {
        SettingsFacility<FragmentT> settings = new SettingsFacility<>(fragmentClass);
        if (SettingsInTab.shouldOpenSettingsInTab()) {
            return SettingsPageStation.newBuilder()
                    .inNewTab()
                    .and(settings)
                    .returning(() -> settings);
        }
        return Outcome.enter(new SettingsStation()).and(settings).returning(() -> settings);
    }

    @Override
    public void declareExtraElements() {
        FragmentElement<FragmentT, ?> fragmentElement =
                declareElement(
                        createFragmentElement(
                                mFragmentClass, assertNonNull(mHostStation.getActivityElement())));
        this.fragmentElement = fragmentElement;

        // SettingsSearchCoordinator shows the search box in the app bar in a posted task, which
        // resizes the settings list. Declare the search box ViewElement (or NoView) so that the
        // facility is only entered after the search box visibility and layout have settled.
        // Scope to R.id.settings_activity because R.id.search_box is also used by the NTP and Hub.
        declareElementFactory(
                fragmentElement,
                delayedElements -> {
                    FragmentT fragment = fragmentElement.value();
                    SettingsHostFragment hostFragment = SettingsHostFragment.get(fragment);
                    boolean isTwoColumn =
                            hostFragment != null
                                    ? hostFragment.isTwoColumnSettingsVisible()
                                    : (fragment.getActivity()
                                                    instanceof SettingsActivity settingsActivity
                                            && settingsActivity.isTwoColumnSettingsVisible());
                    Matcher<View> searchBoxMatcher =
                            allOf(
                                    withId(R.id.search_box),
                                    isDescendantOfA(withId(R.id.settings_activity)));
                    if (mFragmentClass == MainSettings.class || isTwoColumn) {
                        searchBoxElement = delayedElements.declareView(searchBoxMatcher);
                        Element<SettingsSearchCoordinator> searchCoordinatorElement =
                                delayedElements.declareEnterConditionAsElement(
                                        SimpleConditions.uiThreadConditionWithResult(
                                                "SettingsSearchCoordinator available",
                                                fragmentElement,
                                                this::checkSearchCoordinatorAvailable));
                        this.searchCoordinatorElement = searchCoordinatorElement;
                        delayedElements.declareEnterCondition(
                                new SettingsSearchStateCondition(
                                        searchCoordinatorElement,
                                        SettingsSearchCoordinator.FS_SETTINGS));
                    } else {
                        delayedElements.declareNoView(searchBoxMatcher);
                    }
                });
    }

    /** Returns the settings fragment shown in this screen. */
    public FragmentT getFragment() {
        return assertNonNull(fragmentElement).value();
    }

    /**
     * Returns a trigger to close this Settings screen. When hosted in a {@link
     * ChromeTabbedActivity} (Settings in a tab), closes the current tab programmatically because
     * back at the task root on desktop does not close the tab; otherwise presses back.
     */
    @CheckReturnValue
    public TripBuilder closeTo() {
        assertInPhase(Phase.ACTIVE);
        if (mHostStation.getActivity() instanceof ChromeTabbedActivity activity) {
            return ChromeTriggers.closeCurrentTabTo(mHostStation, activity);
        }
        return pressBackTo();
    }

    /** Scrolls to the preference with {@code prefKey} and enters a {@link PreferenceFacility}. */
    public PreferenceFacility scrollToPref(String prefKey) {
        assertInPhase(Phase.ACTIVE);
        FragmentT fragment = getFragment();
        Preference pref = assertNonNull(fragment.findPreference(prefKey));
        String title = assertNonNull(pref.getTitle()).toString();
        PreferenceFacility preference = new PreferenceFacility(title);
        preference.setParent(this);
        return runOnUiThreadTo(() -> fragment.scrollToPreference(prefKey))
                .withPossiblyAlreadyFulfilled()
                .enterFacility(preference);
    }

    /** Opens Settings Search by clicking the search box and dismissing the soft keyboard. */
    public SettingsSearchFacility openSearch() {
        assertInPhase(Phase.ACTIVE);
        SettingsSearchFacility search =
                new SettingsSearchFacility(assertNonNull(searchCoordinatorElement).value());
        search.setParent(this);
        SoftKeyboardFacility keyboard = new SoftKeyboardFacility();
        assertNonNull(searchBoxElement).clickTo().enterFacilities(search, keyboard);
        if (keyboard.softKeyboardElement.value()
                && mHostStation.getActivity().isInMultiWindowMode()) {
            // Wait for split-screen IME shift and layout animations to settle before hiding the
            // keyboard; hiding mid-show can leave WindowManager's appBounds desynced from
            // SurfaceFlinger in the bottom split-screen window.
            waitForQueryEditToSettle(search);
            keyboard.close();
            // Wait for the window to finish sliding back after the IME hides before callers click
            // search results. Avoid keyboard.close(search.queryEditElement): it leaks an un-exited
            // "ViewsSettled" Facility on mHostStation and starts the settle timer before the IME
            // finishes hiding.
            waitForQueryEditToSettle(search);
        } else {
            keyboard.close();
        }
        return search;
    }

    private void waitForQueryEditToSettle(SettingsSearchFacility search) {
        search.noopTo()
                .waitFor(
                        new DisplayedCondition<>(
                                search.queryEditElement.getViewSpec().getViewMatcher(),
                                search.queryEditElement.getViewSpec().getViewClass(),
                                () -> RootSpec.activityRoot(mHostStation.getActivity()),
                                DisplayedCondition.newOptions().withSettleTimeMs(1000).build()));
    }

    private ConditionStatusWithResult<SettingsSearchCoordinator> checkSearchCoordinatorAvailable(
            @Nullable FragmentT fragment) {
        SettingsSearchCoordinator coordinator = getSearchCoordinator(fragment);
        return coordinator != null
                ? fulfilled().withResult(coordinator)
                : awaiting("No SettingsSearchCoordinator").withoutResult();
    }

    private @Nullable SettingsSearchCoordinator getSearchCoordinator(@Nullable FragmentT fragment) {
        SettingsHostFragment host = SettingsHostFragment.get(fragment);
        if (host != null) {
            return host.getSearchCoordinatorForTesting();
        }
        ChromeBaseAppCompatActivity activity = mHostStation.getActivity();
        return activity instanceof SettingsActivity settingsActivity
                ? settingsActivity.getSearchCoordinatorForTesting()
                : null;
    }

    private static <
                    F extends ChromeBaseSettingsFragment,
                    ActivityT extends ChromeBaseAppCompatActivity>
            FragmentElement<F, ActivityT> createFragmentElement(
                    Class<F> fragmentClass, ActivityElement<ActivityT> activityElement) {
        return new FragmentElement<>(fragmentClass, activityElement);
    }
}
