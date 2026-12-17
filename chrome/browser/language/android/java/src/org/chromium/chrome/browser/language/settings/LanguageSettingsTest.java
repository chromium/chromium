// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.language.settings;

import static androidx.test.espresso.Espresso.onView;
import static androidx.test.espresso.action.ViewActions.click;
import static androidx.test.espresso.assertion.ViewAssertions.doesNotExist;
import static androidx.test.espresso.assertion.ViewAssertions.matches;
import static androidx.test.espresso.matcher.ViewMatchers.hasDescendant;
import static androidx.test.espresso.matcher.ViewMatchers.isDisplayed;
import static androidx.test.espresso.matcher.ViewMatchers.isFocusable;
import static androidx.test.espresso.matcher.ViewMatchers.withChild;
import static androidx.test.espresso.matcher.ViewMatchers.withId;
import static androidx.test.espresso.matcher.ViewMatchers.withParent;
import static androidx.test.espresso.matcher.ViewMatchers.withText;

import static org.hamcrest.Matchers.not;
import static org.hamcrest.core.AllOf.allOf;

import android.os.Build;
import android.os.Bundle;
import android.view.View;
import android.widget.ImageView;

import androidx.appcompat.widget.SwitchCompat;
import androidx.recyclerview.widget.RecyclerView;
import androidx.test.espresso.contrib.RecyclerViewActions;
import androidx.test.filters.SmallTest;

import org.junit.Assert;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;

import org.chromium.base.ThreadUtils;
import org.chromium.base.test.util.Batch;
import org.chromium.base.test.util.CommandLineFlags;
import org.chromium.base.test.util.CriteriaHelper;
import org.chromium.base.test.util.DisableIf;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.test.util.Restriction;
import org.chromium.chrome.browser.ChromeBaseAppCompatActivity;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.flags.ChromeSwitches;
import org.chromium.chrome.browser.language.R;
import org.chromium.chrome.browser.preferences.Pref;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.settings.SettingsInTab;
import org.chromium.chrome.browser.settings.SettingsTestRule;
import org.chromium.chrome.browser.translate.TranslateBridge;
import org.chromium.chrome.test.ChromeJUnit4ClassRunner;
import org.chromium.components.browser_ui.widget.RecyclerViewTestUtils;
import org.chromium.components.policy.AbstractAppRestrictionsProvider;
import org.chromium.components.policy.CombinedPolicyProvider;
import org.chromium.components.policy.test.annotations.Policies;
import org.chromium.components.user_prefs.UserPrefs;
import org.chromium.ui.base.DeviceFormFactor;
import org.chromium.ui.listmenu.ListMenuButton;

import java.util.concurrent.atomic.AtomicReference;

/** Tests for the "Languages" settings screen. */
@RunWith(ChromeJUnit4ClassRunner.class)
@CommandLineFlags.Add({
    ChromeSwitches.DISABLE_FIRST_RUN_EXPERIENCE,
    "disable-features=" + ChromeFeatureList.DETAILED_LANGUAGE_SETTINGS
})
@Restriction(DeviceFormFactor.PHONE)
@Batch(Batch.PER_CLASS)
public class LanguageSettingsTest {
    @Rule
    public final SettingsTestRule<LanguageSettings> mSettingsActivityTestRule =
            new SettingsTestRule<>(LanguageSettings.class);

    private ChromeBaseAppCompatActivity mActivity;
    private Profile mProfile;

    @Before
    public void setUp() throws Exception {
        mSettingsActivityTestRule.startSettingsActivity();
        mActivity = mSettingsActivityTestRule.getActivity();
        mProfile =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> mSettingsActivityTestRule.getFragment().getProfile());
    }

    private void addLanguage() {
        onView(withId(R.id.add_language)).check(matches(isDisplayed()));
        RecyclerView acceptLanguageList = mActivity.findViewById(R.id.language_list);
        int originalAcceptLanguageCount = acceptLanguageList.getChildCount();
        // Disable animation to reduce flakiness.
        acceptLanguageList.setItemAnimator(null);

        // Enter "Add language" screen.
        onView(withId(R.id.add_language)).perform(click());
        onView(withId(R.id.language_list)).check(matches(isDisplayed()));
        onView(withId(R.id.language_list))
                .perform(RecyclerViewActions.actionOnItemAtPosition(0, click()));

        // Back to "Language" screen.
        acceptLanguageList = mActivity.findViewById(R.id.language_list);
        RecyclerViewTestUtils.waitForStableRecyclerView(acceptLanguageList);
        if (!SettingsInTab.shouldOpenSettingsInTab()) {
            // Settings in a tab shows the page title in the multi-column header, not in the
            // activity title.
            Assert.assertEquals(
                    mActivity.getString(R.string.language_settings), mActivity.getTitle());
        }
        Assert.assertEquals(
                "Failed to add a new language.",
                originalAcceptLanguageCount + 1,
                acceptLanguageList.getChildCount());
    }

    @Test
    @SmallTest
    public void testContentLanguagesPreferenceNotFocusable() {
        // The ContentLanguagesPreference container should not be focusable.
        // Its internal elements (RecyclerView items, Add Language button) should be focusable.
        onView(withChild(withId(R.id.add_language))).check(matches(not(isFocusable())));
        onView(withId(R.id.add_language)).check(matches(isFocusable()));
    }

    @Test
    @SmallTest
    @DisableIf.Build(sdk_equals = Build.VERSION_CODES.Q, message = "crbug.com/40711481")
    public void testRemoveLanguage() {
        onView(withId(R.id.language_list)).check(matches(isDisplayed()));
        RecyclerView acceptLanguageList = mActivity.findViewById(R.id.language_list);
        int originalAcceptLanguageCount = acceptLanguageList.getChildCount();

        // Enter "Add language" screen.
        addLanguage();

        // The view is recreated so take it once again.
        acceptLanguageList = mActivity.findViewById(R.id.language_list);
        View newLangView =
                acceptLanguageList.findViewHolderForAdapterPosition(originalAcceptLanguageCount)
                        .itemView;

        // Toggle popup menu to remove a language.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    newLangView.findViewById(R.id.more).performClick();
                });
        onView(withText(R.string.remove)).perform(click());
        Assert.assertEquals(
                "The language is not removed.",
                originalAcceptLanguageCount,
                acceptLanguageList.getChildCount());
    }

    @Test
    @SmallTest
    @DisableIf.Build(
            sdk_is_less_than = Build.VERSION_CODES.S,
            message = "Flaky in Q and R, crbug.com/40190787")
    public void testToggleOfferToTranslate() {
        addLanguage();

        // The view is recreated so take it once again.
        RecyclerView acceptLanguageList = mActivity.findViewById(R.id.language_list);
        int originalAcceptLanguageCount = acceptLanguageList.getChildCount();
        View newLangView =
                acceptLanguageList.findViewHolderForAdapterPosition(originalAcceptLanguageCount - 1)
                        .itemView;
        LanguageItem languageItem =
                ((LanguageListBaseAdapter) acceptLanguageList.getAdapter())
                        .getItemByPosition(originalAcceptLanguageCount - 1);

        // Turn on "offer to translate".
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    newLangView.findViewById(R.id.more).performClick();
                });
        onView(withText(R.string.languages_item_option_offer_to_translate)).perform(click());

        // Verify that the "offer to translate" is on.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    Assert.assertFalse(
                            "Language should not be blocked when 'offer to translate' is on.",
                            TranslateBridge.isBlockedLanguage(mProfile, languageItem.getCode()));
                });

        RecyclerViewTestUtils.waitForStableRecyclerView(acceptLanguageList);
        // Open popup menu to verify the drawable (blue tick) is visible.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    newLangView.findViewById(R.id.more).performClick();
                });

        onView(withText(R.string.languages_item_option_offer_to_translate))
                .check(matches(isDisplayed()));

        // The view has to 1. have an id of menu_item_end_icon 2. have a parent with a descendant
        // that has the text languages_item_option_offer_to_translate.
        onView(
                        allOf(
                                withParent(
                                        hasDescendant(
                                                withText(
                                                        R.string
                                                                .languages_item_option_offer_to_translate))),
                                withId(R.id.menu_item_end_icon)))
                .check(
                        (v, e) -> {
                            Assert.assertNotNull(
                                    "There should exist an icon next to the text to indicate "
                                            + "'offer to translate' is on",
                                    ((ImageView) v).getDrawable());
                        });

        // Turn off "offer to translate".
        onView(withText(R.string.languages_item_option_offer_to_translate)).perform(click());

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    Assert.assertTrue(
                            "Language should be blocked when 'offer to translate' is off.",
                            TranslateBridge.isBlockedLanguage(mProfile, languageItem.getCode()));
                });

        // Open popup menu to verify the drawable (blue tick) is invisible.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    newLangView.findViewById(R.id.more).performClick();
                });

        onView(
                        allOf(
                                withParent(
                                        hasDescendant(
                                                withText(
                                                        R.string
                                                                .languages_item_option_offer_to_translate))),
                                withId(R.id.menu_item_end_icon)))
                .check(
                        (v, e) -> {
                            Assert.assertNull(((ImageView) v).getDrawable());
                        });

        // Reset states by toggling popup menu to remove a language.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    newLangView.findViewById(R.id.more).performClick();
                });
        onView(withText(R.string.remove)).perform(click());
    }

    @Test
    @SmallTest
    public void testEnabledAndDisableOfferToTranslate() {
        onView(withId(R.id.language_list)).check(matches(isDisplayed()));
        RecyclerView acceptLanguageList = mActivity.findViewById(R.id.language_list);
        View langView = acceptLanguageList.findViewHolderForAdapterPosition(0).itemView;
        ListMenuButton moreButton = langView.findViewById(R.id.more);
        SwitchCompat pref = mActivity.findViewById(R.id.switchWidget);

        // Restore this after test.
        boolean enabledInDefault = pref.isChecked();
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    boolean enabled =
                            mSettingsActivityTestRule
                                    .getFragment()
                                    .getPrefService()
                                    .getBoolean(Pref.OFFER_TRANSLATE_ENABLED);
                    Assert.assertEquals(
                            "The state of switch widget is different from local preference of "
                                    + "'offer to translate'.",
                            enabledInDefault,
                            enabled);
                });

        // Verify that "offer to translate" is hidden or visible.
        ThreadUtils.runOnUiThreadBlocking((Runnable) moreButton::performClick);
        onView(withText(R.string.languages_item_option_offer_to_translate))
                .check(enabledInDefault ? matches(isDisplayed()) : doesNotExist());

        // Dismiss the popup window.
        ThreadUtils.runOnUiThreadBlocking(moreButton::dismiss);

        // Toggle the switch.
        ThreadUtils.runOnUiThreadBlocking((Runnable) pref::performClick);
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    Assert.assertEquals(
                            "Preference of 'offer to translate' should be toggled when switch "
                                    + "widget is clicked.",
                            !enabledInDefault,
                            mSettingsActivityTestRule
                                    .getFragment()
                                    .getPrefService()
                                    .getBoolean(Pref.OFFER_TRANSLATE_ENABLED));
                });

        ThreadUtils.runOnUiThreadBlocking((Runnable) moreButton::performClick);

        onView(withText(R.string.languages_item_option_offer_to_translate))
                .check(!enabledInDefault ? matches(isDisplayed()) : doesNotExist());

        // Reset state.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mSettingsActivityTestRule
                            .getFragment()
                            .getPrefService()
                            .setBoolean(Pref.OFFER_TRANSLATE_ENABLED, enabledInDefault);
                });
    }

    private static boolean isRecyclerViewSettled(RecyclerView recyclerView) {
        return recyclerView != null
                && recyclerView.isAttachedToWindow()
                && !recyclerView.isComputingLayout()
                && !recyclerView.isAnimating()
                && !recyclerView.isLayoutRequested();
    }

    private RecyclerView waitForLanguageListView(boolean detailedMode) {
        CriteriaHelper.pollUiThread(
                () -> {
                    LanguageSettings fragment = mSettingsActivityTestRule.getFragment();
                    if (!isRecyclerViewSettled(fragment.getListView())) {
                        return false;
                    }
                    return !detailedMode
                            || fragment.findPreference(LanguageSettings.CONTENT_LANGUAGES_KEY)
                                    != null;
                });
        if (detailedMode) {
            ThreadUtils.runOnUiThreadBlocking(
                    () -> {
                        LanguageSettings fragment = mSettingsActivityTestRule.getFragment();
                        Assert.assertNotNull(
                                fragment.findPreference(LanguageSettings.CONTENT_LANGUAGES_KEY));
                        fragment.scrollToPreference(LanguageSettings.CONTENT_LANGUAGES_KEY);
                    });
        }
        AtomicReference<RecyclerView> listRef = new AtomicReference<>();
        CriteriaHelper.pollUiThread(
                () -> {
                    LanguageSettings fragment = mSettingsActivityTestRule.getFragment();
                    if (!isRecyclerViewSettled(fragment.getListView())) {
                        return false;
                    }
                    View fragmentView = fragment.getView();
                    RecyclerView acceptLanguageList =
                            fragmentView == null
                                    ? null
                                    : fragmentView.findViewById(R.id.language_list);
                    if (!isRecyclerViewSettled(acceptLanguageList)
                            || acceptLanguageList.getAdapter() == null) {
                        return false;
                    }
                    listRef.set(acceptLanguageList);
                    return true;
                });
        RecyclerView acceptLanguageList = listRef.get();
        Assert.assertNotNull(acceptLanguageList);
        return acceptLanguageList;
    }

    private LanguageListBaseAdapter waitForLanguageList(boolean detailedMode) {
        RecyclerView acceptLanguageList = waitForLanguageListView(detailedMode);
        LanguageListBaseAdapter adapter =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> (LanguageListBaseAdapter) acceptLanguageList.getAdapter());
        Assert.assertNotNull(adapter);
        return adapter;
    }

    private void waitForForcedLanguages(LanguageListBaseAdapter adapter, String... forcedCodes) {
        CriteriaHelper.pollUiThread(
                () -> {
                    if (!UserPrefs.get(mProfile).isManagedPreference(Pref.FORCED_LANGUAGES)
                            || adapter.getForcedItemCount() != forcedCodes.length
                            || adapter.getItemCount() < forcedCodes.length) {
                        return false;
                    }
                    for (int i = 0; i < forcedCodes.length; i++) {
                        if (!forcedCodes[i].equals(adapter.getItemByPosition(i).getCode())) {
                            return false;
                        }
                    }
                    return true;
                });
    }

    @Test
    @SmallTest
    @Policies.Add({
        @Policies.Item(
                key = "ForcedLanguages",
                stringArray = {"fr", "de"})
    })
    public void testForcedLanguagesPolicyListOrder() {
        LanguageListBaseAdapter adapter = waitForLanguageList(/* detailedMode= */ false);
        waitForForcedLanguages(adapter, "fr", "de");
    }

    @Test
    @SmallTest
    @EnableFeatures(ChromeFeatureList.DETAILED_LANGUAGE_SETTINGS)
    @Policies.Add({
        @Policies.Item(
                key = "ForcedLanguages",
                stringArray = {"fr", "de"})
    })
    public void testForcedLanguagesPolicyListOrderDetailedMode() {
        LanguageListBaseAdapter adapter = waitForLanguageList(/* detailedMode= */ true);
        waitForForcedLanguages(adapter, "fr", "de");
    }

    @Test
    @SmallTest
    @Policies.Add({
        @Policies.Item(
                key = "ForcedLanguages",
                stringArray = {"fr", "de"})
    })
    public void testForcedLanguagesRemoveShowsManagedDialog() {
        RecyclerView acceptLanguageList = waitForLanguageListView(/* detailedMode= */ false);
        LanguageListBaseAdapter adapter =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> (LanguageListBaseAdapter) acceptLanguageList.getAdapter());
        Assert.assertNotNull(adapter);
        waitForForcedLanguages(adapter, "fr", "de");
        RecyclerViewTestUtils.waitForView(acceptLanguageList, 0);

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    RecyclerView.ViewHolder holder =
                            acceptLanguageList.findViewHolderForAdapterPosition(0);
                    Assert.assertNotNull(holder);
                    holder.itemView.findViewById(R.id.more).performClick();
                });
        onView(withText(R.string.remove)).perform(click());
        onView(withText(R.string.settings_languages_managed_dialog_title))
                .check(matches(isDisplayed()));
        onView(withText(R.string.settings_languages_managed_dialog_body))
                .check(matches(isDisplayed()));
        onView(withText(R.string.ok)).perform(click());
        onView(withText(R.string.settings_languages_managed_dialog_title)).check(doesNotExist());
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    Assert.assertEquals("fr", adapter.getItemByPosition(0).getCode());
                    Assert.assertEquals("de", adapter.getItemByPosition(1).getCode());
                });
    }

    @Test
    @SmallTest
    public void testForcedLanguagesLiveRefresh() {
        LanguageListBaseAdapter adapter = waitForLanguageList(/* detailedMode= */ false);
        CriteriaHelper.pollUiThread(
                () ->
                        !UserPrefs.get(mProfile).isManagedPreference(Pref.FORCED_LANGUAGES)
                                && adapter.getForcedItemCount() == 0);

        try {
            Bundle updatedRestrictions = new Bundle();
            updatedRestrictions.putStringArray("ForcedLanguages", new String[] {"es"});
            AbstractAppRestrictionsProvider.setTestRestrictions(updatedRestrictions);
            ThreadUtils.runOnUiThreadBlocking(CombinedPolicyProvider.get()::refreshPolicies);
            waitForForcedLanguages(adapter, "es");
        } finally {
            AbstractAppRestrictionsProvider.setTestRestrictions(null);
            ThreadUtils.runOnUiThreadBlocking(CombinedPolicyProvider.get()::refreshPolicies);
            CriteriaHelper.pollUiThread(
                    () -> !UserPrefs.get(mProfile).isManagedPreference(Pref.FORCED_LANGUAGES));
        }
    }
}
