// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.test.transit.settings;

import static androidx.test.espresso.matcher.ViewMatchers.withId;

import static org.chromium.build.NullUtil.assertNonNull;

import android.view.View;

import androidx.preference.Preference;

import com.google.errorprone.annotations.CheckReturnValue;

import org.chromium.base.test.transit.ActivityElement;
import org.chromium.base.test.transit.Facility;
import org.chromium.base.test.transit.FragmentElement;
import org.chromium.base.test.transit.Outcome;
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
import org.chromium.chrome.test.transit.ChromeTriggers;

/**
 * The contents of a Settings screen: a {@link ChromeBaseSettingsFragment} and the search box.
 *
 * <p>Use {@link #showing(Class)} as the {@link Outcome} to open browser-initiated Settings and
 * {@link #closeTo()} to close it. Use {@link #getHostStation()} for host-level operations such as
 * {@code TransitAsserts.assertFinalDestination(settings.getHostStation(), settings)} or {@link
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

    public SettingsFacility(Class<FragmentT> fragmentClass) {
        mFragmentClass = fragmentClass;
    }

    /**
     * Outcome: browser-initiated Settings is open showing {@code fragmentClass}.
     *
     * <p>Standalone tests using {@code SettingsTestRule} or {@code SettingsActivityTestRule} launch
     * {@code SettingsActivity} / {@code SettingsInTabTestActivity} rather than a browser tab, so
     * they should enter {@link SettingsStation} explicitly with a {@link SettingsFacility}.
     */
    public static <FragmentT extends ChromeBaseSettingsFragment>
            Outcome<SettingsFacility<FragmentT>> showing(Class<FragmentT> fragmentClass) {
        SettingsFacility<FragmentT> settings = new SettingsFacility<>(fragmentClass);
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
                    if (mFragmentClass == MainSettings.class || isTwoColumn) {
                        searchBoxElement = delayedElements.declareView(withId(R.id.search_box));
                    } else {
                        delayedElements.declareNoView(withId(R.id.search_box));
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

    private static <
                    F extends ChromeBaseSettingsFragment,
                    ActivityT extends ChromeBaseAppCompatActivity>
            FragmentElement<F, ActivityT> createFragmentElement(
                    Class<F> fragmentClass, ActivityElement<ActivityT> activityElement) {
        return new FragmentElement<>(fragmentClass, activityElement);
    }
}
