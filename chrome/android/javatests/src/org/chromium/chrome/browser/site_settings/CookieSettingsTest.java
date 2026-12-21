// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.site_settings;

import static androidx.test.espresso.Espresso.onView;
import static androidx.test.espresso.assertion.ViewAssertions.matches;
import static androidx.test.espresso.matcher.ViewMatchers.isDescendantOfA;
import static androidx.test.espresso.matcher.ViewMatchers.isDisplayed;
import static androidx.test.espresso.matcher.ViewMatchers.withId;
import static androidx.test.espresso.matcher.ViewMatchers.withText;

import static org.hamcrest.CoreMatchers.allOf;
import static org.junit.Assert.assertEquals;

import static org.chromium.base.test.transit.ViewFinder.waitForView;

import android.os.Bundle;
import android.view.View;

import androidx.annotation.IdRes;
import androidx.test.filters.SmallTest;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;

import org.chromium.base.ThreadUtils;
import org.chromium.base.test.util.Batch;
import org.chromium.base.test.util.CommandLineFlags;
import org.chromium.base.test.util.CriteriaHelper;
import org.chromium.base.test.util.Feature;
import org.chromium.base.test.util.UserActionTester;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.flags.ChromeSwitches;
import org.chromium.chrome.browser.init.ChromeBrowserInitializer;
import org.chromium.chrome.browser.profiles.ProfileManager;
import org.chromium.chrome.browser.settings.SettingsActivityInterface;
import org.chromium.chrome.browser.settings.SettingsTestRule;
import org.chromium.chrome.test.ChromeJUnit4ClassRunner;
import org.chromium.chrome.test.util.ChromeRenderTestRule;
import org.chromium.components.browser_ui.site_settings.CookieSettingsPreference;
import org.chromium.components.browser_ui.site_settings.SingleCategorySettings;
import org.chromium.components.browser_ui.site_settings.SiteSettingsCategory;
import org.chromium.components.browser_ui.widget.RadioButtonWithDescription;
import org.chromium.components.content_settings.CookieControlsMode;
import org.chromium.components.content_settings.PrefNames;
import org.chromium.components.user_prefs.UserPrefs;
import org.chromium.ui.test.util.RenderTestRule;
import org.chromium.ui.test.util.RenderTestRule.Component;

import java.io.IOException;

/** Render tests for the Cookie page and subpages under Settings > Site Settings > Cookies. */
@RunWith(ChromeJUnit4ClassRunner.class)
@Batch(Batch.PER_CLASS)
@CommandLineFlags.Add({ChromeSwitches.DISABLE_FIRST_RUN_EXPERIENCE})
public class CookieSettingsTest {
    private static final int RENDER_TEST_REVISION = 4;

    @Rule
    public SettingsTestRule<SingleCategorySettings> mSettingsTestRule =
            new SettingsTestRule<>(SingleCategorySettings.class);

    @Rule
    public ChromeRenderTestRule mRenderTestRule =
            ChromeRenderTestRule.Builder.withPublicCorpus()
                    .setRevision(RENDER_TEST_REVISION)
                    .setDescription("Vectorize expand_more and expand_less icons")
                    .setBugComponent(Component.UI_BROWSER_MOBILE_SETTINGS)
                    .build();

    private UserActionTester mUserActionTester;

    @Before
    public void setUp() {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    ChromeBrowserInitializer.getInstance().handleSynchronousStartup();
                    resetCookieControlsMode();
                });
        Bundle fragmentArgs = new Bundle();
        fragmentArgs.putString(
                SingleCategorySettings.EXTRA_CATEGORY,
                SiteSettingsCategory.preferenceKey(SiteSettingsCategory.Type.THIRD_PARTY_COOKIES));
        mSettingsTestRule.startSettingsActivity(fragmentArgs);
        waitForCookieToggleReady();
        mUserActionTester = new UserActionTester();
    }

    @After
    public void tearDown() {
        if (mUserActionTester != null) {
            mUserActionTester.tearDown();
        }
        if (ProfileManager.isInitialized()) {
            ThreadUtils.runOnUiThreadBlocking(this::resetCookieControlsMode);
        }
    }

    private void resetCookieControlsMode() {
        UserPrefs.get(ProfileManager.getLastUsedRegularProfile())
                .setInteger(PrefNames.COOKIE_CONTROLS_MODE, CookieControlsMode.INCOGNITO_ONLY);
    }

    private @Nullable CookieSettingsPreference getReadyCookieToggle() {
        if (!(mSettingsTestRule.getActivity() instanceof SettingsActivityInterface)) {
            return null;
        }
        SettingsActivityInterface host =
                (SettingsActivityInterface) mSettingsTestRule.getActivity();
        if (!(host.getMainFragment() instanceof SingleCategorySettings)) {
            return null;
        }
        SingleCategorySettings fragment = (SingleCategorySettings) host.getMainFragment();
        if (!fragment.isAdded()) {
            return null;
        }
        View listView = fragment.getListView();
        CookieSettingsPreference cookieToggle =
                fragment.findPreference(SingleCategorySettings.COOKIE_TOGGLE);
        if (listView == null || cookieToggle == null) return null;
        RadioButtonWithDescription allowButton =
                listView.findViewById(R.id.allow_third_party_with_aux);
        RadioButtonWithDescription blockButton =
                listView.findViewById(R.id.block_third_party_with_aux);
        if (allowButton == null || blockButton == null) return null;
        boolean ready =
                allowButton.isAttachedToWindow()
                        && blockButton.isAttachedToWindow()
                        && allowButton.isLaidOut()
                        && blockButton.isLaidOut()
                        && cookieToggle.getButton(CookieControlsMode.INCOGNITO_ONLY) == allowButton
                        && cookieToggle.getButton(CookieControlsMode.BLOCK_THIRD_PARTY)
                                == blockButton;
        return ready ? cookieToggle : null;
    }

    private void waitForCookieToggleReady() {
        CriteriaHelper.pollUiThread(
                () -> getReadyCookieToggle() != null,
                "CookieSettingsPreference was not bound and laid out.");
    }

    private void clickCookieOptionAndWait(
            @IdRes int buttonId, @CookieControlsMode int expectedMode) {
        waitForView(withId(buttonId)).click();
        CriteriaHelper.pollUiThread(
                () -> {
                    CookieSettingsPreference cookieToggle = getReadyCookieToggle();
                    return cookieToggle != null
                            && Integer.valueOf(expectedMode).equals(cookieToggle.getState())
                            && cookieToggle.isButtonCheckedForTesting(expectedMode);
                },
                "CookieSettingsPreference did not settle to mode " + expectedMode);
    }

    private void clickAuxButton(@IdRes int buttonId) {
        waitForView(allOf(withId(R.id.expand_arrow), isDescendantOfA(withId(buttonId)))).click();
    }

    @Test
    @SmallTest
    public void shouldRecordUserActionWhenCookiePreferenceChanges() throws IOException {
        clickCookieOptionAndWait(
                R.id.block_third_party_with_aux, CookieControlsMode.BLOCK_THIRD_PARTY);
        assertEquals(1, mUserActionTester.getActionCount("Settings.ThirdPartyCookies.Block"));
        clickCookieOptionAndWait(
                R.id.allow_third_party_with_aux, CookieControlsMode.INCOGNITO_ONLY);
        assertEquals(1, mUserActionTester.getActionCount("Settings.ThirdPartyCookies.Allow"));
    }

    @Test
    @SmallTest
    public void shouldDisplayAllowDescriptionWhenAuxButtonClicked() throws IOException {
        clickCookieOptionAndWait(
                R.id.allow_third_party_with_aux, CookieControlsMode.INCOGNITO_ONLY);
        clickAuxButton(R.id.allow_third_party_with_aux);
        waitForView(
                withText(R.string.settings_cookies_block_third_party_settings_allow_bullet_one));
        onView(withText(R.string.settings_cookies_block_third_party_settings_allow_bullet_two))
                .check(matches(isDisplayed()));
        onView(withText(R.string.settings_cookies_block_third_party_settings_allow_bullet_three))
                .check(matches(isDisplayed()));
    }

    @Test
    @SmallTest
    public void shouldDisplayBlockDescriptionWhenAuxButtonClicked() throws IOException {
        clickCookieOptionAndWait(
                R.id.block_third_party_with_aux, CookieControlsMode.BLOCK_THIRD_PARTY);
        clickAuxButton(R.id.block_third_party_with_aux);
        waitForView(withText(R.string.website_settings_category_cookie_block_third_party_subtitle));
        onView(withText(R.string.settings_cookies_block_third_party_settings_block_bullet_one))
                .check(matches(isDisplayed()));
        onView(withText(R.string.settings_cookies_block_third_party_settings_block_bullet_two))
                .check(matches(isDisplayed()));
        onView(withText(R.string.settings_cookies_block_third_party_settings_block_bullet_three))
                .check(matches(isDisplayed()));
    }

    @Test
    @SmallTest
    @Feature({"RenderTest"})
    public void renderAllowDescriptionWhenAuxButtonClicked() throws IOException {
        clickCookieOptionAndWait(
                R.id.allow_third_party_with_aux, CookieControlsMode.INCOGNITO_ONLY);
        clickAuxButton(R.id.allow_third_party_with_aux);

        mRenderTestRule.render(
                getRootView(R.string.website_settings_category_cookie_allow_third_party_subtitle),
                "settings_cookie_rws_subpage_allow");
    }

    @Test
    @SmallTest
    @Feature({"RenderTest"})
    public void renderBlockDescriptionWhenAuxButtonClicked() throws IOException {
        clickCookieOptionAndWait(
                R.id.block_third_party_with_aux, CookieControlsMode.BLOCK_THIRD_PARTY);
        clickAuxButton(R.id.block_third_party_with_aux);

        mRenderTestRule.render(
                getRootView(R.string.website_settings_category_cookie_block_third_party_subtitle),
                "settings_cookie_subpage_block");
    }

    private View getRootView(int text) {
        View[] view = {null};
        waitForView(withText(text)).check((v, e) -> view[0] = v.getRootView());
        ThreadUtils.runOnUiThreadBlocking(() -> RenderTestRule.sanitize(view[0]));
        return view[0];
    }
}
