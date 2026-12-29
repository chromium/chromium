// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.settings;

import static androidx.test.espresso.Espresso.onView;
import static androidx.test.espresso.Espresso.pressBack;
import static androidx.test.espresso.action.ViewActions.click;
import static androidx.test.espresso.assertion.ViewAssertions.doesNotExist;
import static androidx.test.espresso.assertion.ViewAssertions.matches;
import static androidx.test.espresso.contrib.RecyclerViewActions.scrollTo;
import static androidx.test.espresso.intent.Intents.intended;
import static androidx.test.espresso.intent.Intents.intending;
import static androidx.test.espresso.intent.matcher.IntentMatchers.hasAction;
import static androidx.test.espresso.intent.matcher.IntentMatchers.hasExtra;
import static androidx.test.espresso.intent.matcher.IntentMatchers.hasFlag;
import static androidx.test.espresso.matcher.RootMatchers.isDialog;
import static androidx.test.espresso.matcher.ViewMatchers.hasDescendant;
import static androidx.test.espresso.matcher.ViewMatchers.isDescendantOfA;
import static androidx.test.espresso.matcher.ViewMatchers.isDisplayed;
import static androidx.test.espresso.matcher.ViewMatchers.withContentDescription;
import static androidx.test.espresso.matcher.ViewMatchers.withId;
import static androidx.test.espresso.matcher.ViewMatchers.withParent;
import static androidx.test.espresso.matcher.ViewMatchers.withText;

import static org.hamcrest.CoreMatchers.allOf;
import static org.hamcrest.CoreMatchers.anyOf;
import static org.hamcrest.CoreMatchers.not;
import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.ArgumentMatchers.argThat;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.clearInvocations;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import static org.chromium.base.test.transit.ViewFinder.waitForNoView;
import static org.chromium.base.test.transit.ViewFinder.waitForView;

import android.app.Activity;
import android.app.Instrumentation.ActivityResult;
import android.content.Context;
import android.content.Intent;
import android.graphics.drawable.GradientDrawable;
import android.graphics.drawable.LayerDrawable;
import android.os.Looper;
import android.provider.Settings;
import android.text.TextUtils;
import android.view.View;
import android.widget.TextView;

import androidx.annotation.Nullable;
import androidx.core.view.accessibility.AccessibilityNodeInfoCompat;
import androidx.fragment.app.FragmentManager;
import androidx.lifecycle.Lifecycle;
import androidx.preference.Preference;
import androidx.preference.PreferenceGroupAdapter;
import androidx.preference.PreferenceScreen;
import androidx.recyclerview.widget.RecyclerView;
import androidx.test.espresso.contrib.RecyclerViewActions;
import androidx.test.espresso.intent.Intents;
import androidx.test.filters.LargeTest;
import androidx.test.filters.MediumTest;
import androidx.test.filters.SmallTest;
import androidx.test.platform.app.InstrumentationRegistry;

import org.hamcrest.Matcher;
import org.hamcrest.Matchers;
import org.junit.After;
import org.junit.Assert;
import org.junit.Assume;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.rules.RuleChain;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.Mock;
import org.mockito.Mockito;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;

import org.chromium.base.ContextUtils;
import org.chromium.base.DeviceInfo;
import org.chromium.base.FeatureOverrides;
import org.chromium.base.PackageManagerUtils;
import org.chromium.base.ThreadUtils;
import org.chromium.base.test.util.Batch;
import org.chromium.base.test.util.CommandLineFlags;
import org.chromium.base.test.util.Criteria;
import org.chromium.base.test.util.CriteriaHelper;
import org.chromium.base.test.util.DisabledTest;
import org.chromium.base.test.util.Feature;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.base.test.util.RequiresRestart;
import org.chromium.base.test.util.Restriction;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.about_settings.AboutChromeSettings;
import org.chromium.chrome.browser.autofill.settings.AutofillAndPasswordsFragment;
import org.chromium.chrome.browser.autofill.settings.AutofillAndPasswordsFragment.AutofillSettingsReferrer;
import org.chromium.chrome.browser.download.settings.DownloadSettings;
import org.chromium.chrome.browser.feature_engagement.TrackerFactory;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.flags.ChromeSwitches;
import org.chromium.chrome.browser.homepage.HomepageManager;
import org.chromium.chrome.browser.homepage.HomepageTestRule;
import org.chromium.chrome.browser.homepage.settings.HomepageSettings;
import org.chromium.chrome.browser.language.settings.LanguageSettings;
import org.chromium.chrome.browser.password_manager.PasswordManagerUtilBridge;
import org.chromium.chrome.browser.password_manager.PasswordManagerUtilBridgeJni;
import org.chromium.chrome.browser.preferences.Pref;
import org.chromium.chrome.browser.privacy.settings.PrivacySettings;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileManager;
import org.chromium.chrome.browser.profiles.ProfileTokenProvider;
import org.chromium.chrome.browser.safety_hub.SafetyHubFragment;
import org.chromium.chrome.browser.search_engines.TemplateUrlServiceFactory;
import org.chromium.chrome.browser.search_engines.settings.SearchEngineSettings;
import org.chromium.chrome.browser.settings.startup.OnStartupSettingsFragment;
import org.chromium.chrome.browser.signin.SigninAndHistorySyncActivityLauncherImpl;
import org.chromium.chrome.browser.signin.services.DisplayableProfileData;
import org.chromium.chrome.browser.subscription_eligibility.SubscriptionEligibilityService;
import org.chromium.chrome.browser.subscription_eligibility.SubscriptionEligibilityServiceFactory;
import org.chromium.chrome.browser.sync.FakeSyncServiceImpl;
import org.chromium.chrome.browser.sync.SyncServiceFactory;
import org.chromium.chrome.browser.sync.SyncTestRule;
import org.chromium.chrome.browser.sync.settings.ManageSyncSettings;
import org.chromium.chrome.browser.sync.settings.SignInPreference;
import org.chromium.chrome.browser.tasks.tab_management.TabsSettings;
import org.chromium.chrome.browser.toolbar.settings.AddressBarSettingsFragment;
import org.chromium.chrome.browser.tracing.settings.DeveloperSettings;
import org.chromium.chrome.browser.ttc.TtcKeyedService;
import org.chromium.chrome.browser.ttc.TtcKeyedServiceFactory;
import org.chromium.chrome.browser.ttc.settings.TtcSettings;
import org.chromium.chrome.browser.ui.default_browser_promo.DefaultBrowserPromoUtils;
import org.chromium.chrome.browser.ui.messages.snackbar.SnackbarManager;
import org.chromium.chrome.browser.ui.signin.BottomSheetSigninAndHistorySyncConfig;
import org.chromium.chrome.browser.ui.signin.BottomSheetSigninAndHistorySyncConfig.NoAccountSigninMode;
import org.chromium.chrome.browser.ui.signin.BottomSheetSigninAndHistorySyncConfig.WithAccountSigninMode;
import org.chromium.chrome.browser.ui.signin.BottomSheetSigninAndHistorySyncCoordinator;
import org.chromium.chrome.browser.ui.signin.SigninAndHistorySyncActivityLauncher;
import org.chromium.chrome.browser.ui.signin.history_sync.HistorySyncConfig;
import org.chromium.chrome.test.ChromeJUnit4ClassRunner;
import org.chromium.chrome.test.transit.AutoResetCtaTransitTestRule;
import org.chromium.chrome.test.transit.ChromeTransitTestRules;
import org.chromium.chrome.test.util.ChromeRenderTestRule;
import org.chromium.chrome.test.util.browser.signin.SigninTestRule;
import org.chromium.components.browser_ui.accessibility.AccessibilitySettings;
import org.chromium.components.browser_ui.settings.search.SettingsIndexData;
import org.chromium.components.browser_ui.site_settings.SiteSettings;
import org.chromium.components.browser_ui.styles.NewLabelUtils;
import org.chromium.components.feature_engagement.EventConstants;
import org.chromium.components.feature_engagement.FeatureConstants;
import org.chromium.components.feature_engagement.FeatureProperties;
import org.chromium.components.feature_engagement.Tracker;
import org.chromium.components.feature_engagement.UiFormat;
import org.chromium.components.policy.test.annotations.Policies;
import org.chromium.components.prefs.PrefService;
import org.chromium.components.search_engines.TemplateUrl;
import org.chromium.components.search_engines.TemplateUrlService;
import org.chromium.components.signin.SigninFeatures;
import org.chromium.components.signin.base.AccountInfo;
import org.chromium.components.signin.base.CoreAccountInfo;
import org.chromium.components.signin.metrics.SigninAccessPoint;
import org.chromium.components.signin.test.util.AccountCapabilitiesBuilder;
import org.chromium.components.signin.test.util.TestAccounts;
import org.chromium.components.user_prefs.UserPrefs;
import org.chromium.ui.base.DeviceFormFactor;
import org.chromium.ui.test.util.GmsCoreVersionRestriction;

import java.io.IOException;
import java.util.ArrayList;
import java.util.List;
import java.util.concurrent.atomic.AtomicBoolean;

/** Test for {@link MainSettings}. Main purpose is to have a quick confidence check on the xml. */
@RunWith(ChromeJUnit4ClassRunner.class)
@CommandLineFlags.Add({ChromeSwitches.DISABLE_FIRST_RUN_EXPERIENCE, "show-autofill-signatures"})
@Batch(Batch.PER_CLASS)
@DisableFeatures({ChromeFeatureList.DATA_SHARING})
@EnableFeatures(
        ChromeFeatureList.HOME_BUTTON_REMOVAL
                + ":set_default_to_false_on_homepage_on_desktop/false")
public class MainSettingsFragmentTest {
    private static final String SEARCH_ENGINE_SHORT_NAME = "Google";
    private static final String ADVANCED_SECTION = "advanced_section";

    private static final int RENDER_TEST_REVISION = 15;
    private static final String RENDER_TEST_DESCRIPTION =
            "Alert icon on identity error for signed in users";

    private final HomepageTestRule mHomepageTestRule = new HomepageTestRule();

    private final SyncTestRule mSyncTestRule = new SyncTestRule();

    private final AutoResetCtaTransitTestRule mCtaTestRule =
            ChromeTransitTestRules.fastAutoResetCtaActivityRule();

    private final SettingsTestRule<MainSettings> mSettingsTestRule =
            new SettingsTestRule<>(MainSettings.class);

    // SettingsActivity needs to be initialized and destroyed with the mock
    // signin environment setup in SyncTestRule
    @Rule public final MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Rule
    public final RuleChain mRuleChain =
            RuleChain.outerRule(mSyncTestRule)
                    .around(mCtaTestRule)
                    .around(mHomepageTestRule)
                    .around(mSettingsTestRule);

    @Rule
    public ChromeRenderTestRule mRenderTestRule =
            ChromeRenderTestRule.Builder.withPublicCorpus()
                    .setRevision(RENDER_TEST_REVISION)
                    .setDescription(RENDER_TEST_DESCRIPTION)
                    .setBugComponent(ChromeRenderTestRule.Component.UI_BROWSER_MOBILE_SETTINGS)
                    .build();

    @Mock public TemplateUrlService mMockTemplateUrlService;
    @Mock public TemplateUrl mMockSearchEngine;

    @Mock private PasswordManagerUtilBridge.Natives mPasswordManagerUtilBridgeJniMock;

    @Mock private SigninAndHistorySyncActivityLauncher mSigninAndHistorySyncActivityLauncher;
    @Mock private BottomSheetSigninAndHistorySyncCoordinator mSigninCoordinator;

    @Mock private Tracker mTestTracker;
    @Mock private DefaultBrowserPromoUtils mMockDefaultBrowserPromoUtils;

    @Mock private SettingsIndexData mSearchIndexDataMock;

    @Mock private SubscriptionEligibilityService mSubscriptionEligibilityService;

    private MainSettings mMainSettings;

    @Before
    public void setup() {
        Intents.init();
        mCtaTestRule.startOnBlankPage();
        // ObservableSupplier needs a Looper.
        if (Looper.myLooper() == null) {
            Looper.prepare();
        }
        InstrumentationRegistry.getInstrumentation().setInTouchMode(true);
        PasswordManagerUtilBridgeJni.setInstanceForTesting(mPasswordManagerUtilBridgeJniMock);
        SigninAndHistorySyncActivityLauncherImpl.setLauncherForTest(
                mSigninAndHistorySyncActivityLauncher);
        DeveloperSettings.setIsEnabledForTests(true);

        // Keep render tests consistent by suppressing "new" labels.
        TrackerFactory.setTrackerForTests(mTestTracker);

        when(mSigninAndHistorySyncActivityLauncher
                        .createBottomSheetSigninCoordinatorAndObserveAddAccountResult(
                                any(), any(), any(), any(), any(), any(), any(), any(), any(),
                                anyInt()))
                .thenReturn(mSigninCoordinator);
    }

    @After
    public void tearDown() {
        Intents.release();
        if (mSyncTestRule.getSigninTestRule().getPrimaryAccount() != null) {
            mSyncTestRule.getSigninTestRule().forceSignOut();
        }
    }

    @Test
    @LargeTest
    @Feature({"RenderTest"})
    @Policies.Add({@Policies.Item(key = "BrowserSignin", string = "0")})
    @DisabledTest(message = "https://crbug.com/433576895")
    @RequiresRestart("Uses enterprise policy annotation")
    public void testRenderSigninDisabledByPolicyAccountRow() throws IOException {
        startSettings();
        waitForOptionsMenu();

        onView(allOf(withId(R.id.recycler_view), isDescendantOfA(withId(R.id.preferences_header))))
                .perform(scrollTo(hasDescendant(withText(R.string.signin_settings_title))));

        onView(withId(R.id.account_management_account_row)).check(matches(isDisplayed()));

        View accountRow =
                mSettingsTestRule.getActivity().findViewById(R.id.account_management_account_row);
        ChromeRenderTestRule.sanitize(accountRow);
        mRenderTestRule.render(accountRow, "main_settings_signin_disabled_by_policy_account");
    }

    /** Test for the "Account" section. */
    @Test
    @SmallTest
    @DisableFeatures(ChromeFeatureList.ANDROID_BOTTOM_BAR)
    public void testStartup() {
        startSettings();

        // For non-signed-in users, the section contains the generic header.
        assertSettingsExists(MainSettings.PREF_SIGN_IN, null);
        Assert.assertTrue(
                "Google services preference should be shown",
                mMainSettings.findPreference(MainSettings.PREF_GOOGLE_SERVICES).isVisible());

        // SignInPreference status check.
        // As the user is not signed in, sign in promo and section header will show. Sync preference
        // will be hidden.
        Assert.assertTrue(
                "Account section header should be visible.",
                mMainSettings
                        .findPreference(MainSettings.PREF_ACCOUNT_AND_GOOGLE_SERVICES_SECTION)
                        .isVisible());

        // Assert for "Basics" section
        assertSettingsExists(MainSettings.PREF_SEARCH_ENGINE, SearchEngineSettings.class);
        assertSettingsExists(
                MainSettings.PREF_AUTOFILL_AND_PASSWORDS, AutofillAndPasswordsFragment.class);
        if (supportNotificationSettings()) {
            assertSettingsExists(MainSettings.PREF_NOTIFICATIONS, null);
        } else {
            Assert.assertNull(
                    "Notification setting should be hidden",
                    mMainSettings.findPreference(MainSettings.PREF_NOTIFICATIONS));
        }
        assertSettingsExists(MainSettings.PREF_HOMEPAGE, HomepageSettings.class);

        // Verification for summary for the search engine and the homepage
        Assert.assertEquals(
                "Homepage summary is different than homepage state",
                mMainSettings.getString(R.string.text_on),
                mMainSettings.findPreference(MainSettings.PREF_HOMEPAGE).getSummary().toString());

        // Assert for advanced section
        assertSettingsExists("privacy", PrivacySettings.class);
        if (DeviceInfo.isAutomotive()) {
            Assert.assertNull(
                    "Safety check should not be shown on automotive",
                    mMainSettings.findPreference(MainSettings.PREF_SAFETY_HUB));
        } else {
            assertSettingsExists(MainSettings.PREF_SAFETY_HUB, SafetyHubFragment.class);
        }
        assertSettingsExists("accessibility", AccessibilitySettings.class);
        assertSettingsExists("content_settings", SiteSettings.class);
        assertSettingsExists("languages", LanguageSettings.class);
        assertSettingsExists(MainSettings.PREF_DOWNLOADS, DownloadSettings.class);
        assertSettingsExists(MainSettings.PREF_DEVELOPER, DeveloperSettings.class);
        assertSettingsExists("about_chrome", AboutChromeSettings.class);
    }

    @Test
    @SmallTest
    @EnableFeatures(ChromeFeatureList.SETTINGS_IA_REORGANIZATION)
    public void testSettingsIaReorganization_dropsHeadersAndGroupsRows() {
        startSettings();

        // The category headers are removed from the screen.
        Assert.assertNull(
                mMainSettings.findPreference(
                        MainSettings.PREF_ACCOUNT_AND_GOOGLE_SERVICES_SECTION));
        Assert.assertNull(mMainSettings.findPreference(MainSettings.PREF_BASICS_SECTION));
        Assert.assertNull(mMainSettings.findPreference(ADVANCED_SECTION));

        // Each row reports its top-level group as its section id.
        assertSectionId(
                SettingsIaArmHelper.GROUP_USER_AND_ACCOUNT, MainSettings.PREF_GOOGLE_SERVICES);
        assertSectionId(SettingsIaArmHelper.GROUP_SAFETY_AND_PROTECTION, MainSettings.PREF_PRIVACY);
        assertSectionId(
                SettingsIaArmHelper.GROUP_SAFETY_AND_PROTECTION,
                MainSettings.PREF_AUTOFILL_AND_PASSWORDS);
        assertSectionId(SettingsIaArmHelper.GROUP_PERSONALIZATION, MainSettings.PREF_SEARCH_ENGINE);
        assertSectionId(SettingsIaArmHelper.GROUP_PERSONALIZATION, MainSettings.PREF_APPEARANCE);
        assertSectionId(SettingsIaArmHelper.GROUP_SUPPORT, MainSettings.PREF_DOWNLOADS);
        assertSectionId(SettingsIaArmHelper.GROUP_SUPPORT, MainSettings.PREF_ABOUT_CHROME);

        // The visible rows besides the promo card and search header follow the group layout
        // exactly. Rows that this configuration hides are skipped.
        List<String> expected = new ArrayList<>();
        for (SettingsIaArmHelper.Group group : SettingsIaArmHelper.getGroups()) {
            for (String key : group.keys) {
                Preference pref = mMainSettings.findPreference(key);
                if (pref != null && pref.isVisible()) expected.add(key);
            }
        }
        Assert.assertEquals(expected, getVisibleGroupedKeysInOrder());
    }

    @Test
    @SmallTest
    @EnableFeatures(ChromeFeatureList.SETTINGS_IA_REORGANIZATION)
    public void testSettingsIaReorganization_readdedRowKeepsGroupAndOrder() {
        startSettings();
        List<String> before = getVisibleGroupedKeysInOrder();
        Assert.assertTrue(before.contains(MainSettings.PREF_DEVELOPER));

        // Remove the developer row, then add it back.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    DeveloperSettings.setIsEnabledForTests(false);
                    mMainSettings.onSignInAllowedChanged();
                });
        Assert.assertNull(mMainSettings.findPreference(MainSettings.PREF_DEVELOPER));
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    DeveloperSettings.setIsEnabledForTests(true);
                    mMainSettings.onSignInAllowedChanged();
                });

        assertSectionId(SettingsIaArmHelper.GROUP_SUPPORT, MainSettings.PREF_DEVELOPER);
        Assert.assertEquals(before, getVisibleGroupedKeysInOrder());
    }

    @Test
    @SmallTest
    @EnableFeatures(ChromeFeatureList.SETTINGS_IA_REORGANIZATION)
    public void testSettingsIaReorganization_firstRowOfGroupAnnouncesGroupName() {
        startSettings();

        // Privacy and security is the first row of the safety and protection group in every
        // arm, followed by Autofill and passwords.
        CharSequence firstRow = getRowAccessibilityLabel(MainSettings.PREF_PRIVACY);
        String groupName = mMainSettings.getString(R.string.prefs_group_safety_and_protection);
        assertTrue(
                "Unexpected label: " + firstRow,
                firstRow != null && firstRow.toString().startsWith(groupName + ", "));
        assertNull(getRowAccessibilityLabel(MainSettings.PREF_AUTOFILL_AND_PASSWORDS));
    }

    @Test
    @SmallTest
    @EnableFeatures(ChromeFeatureList.SETTINGS_IA_REORGANIZATION + ":arm/direction_3")
    public void testSettingsIaReorganization_rowIconColors() {
        startSettings();

        assertRowIconColor(MainSettings.PREF_PRIVACY, SettingsIconFactory.IconColor.CYAN);
        assertRowIconColor(
                MainSettings.PREF_AUTOFILL_AND_PASSWORDS, SettingsIconFactory.IconColor.CYAN);
        assertRowIconColor(MainSettings.PREF_CONTENT_SETTINGS, SettingsIconFactory.IconColor.CYAN);
        assertRowIconColor(MainSettings.PREF_APPEARANCE, SettingsIconFactory.IconColor.ORANGE);
        assertRowIconColor(MainSettings.PREF_TABS, SettingsIconFactory.IconColor.ORANGE);
        assertRowIconColor(MainSettings.PREF_SEARCH_ENGINE, SettingsIconFactory.IconColor.PURPLE);
    }

    /** Asserts the row of {@code key} shows its icon in {@code iconColor}. */
    private void assertRowIconColor(String key, @SettingsIconFactory.IconColor int iconColor) {
        Preference preference = mMainSettings.findPreference(key);
        Assert.assertNotNull(key, preference);
        GradientDrawable circle =
                (GradientDrawable) ((LayerDrawable) preference.getIcon()).getDrawable(0);
        Assert.assertEquals(
                key,
                SettingsIconFactory.getContainerColor(mMainSettings.requireContext(), iconColor),
                circle.getColor().getDefaultColor());
    }

    @Test
    @SmallTest
    @DisableFeatures(ChromeFeatureList.SETTINGS_IA_REORGANIZATION)
    public void testSettingsIaReorganizationDisabled_noGroupNameAnnounced() {
        startSettings();

        Assert.assertFalse(
                mMainSettings.getListView().getCompatAccessibilityDelegate()
                        instanceof SectionTitleAccessibilityDelegate);
    }

    /** Returns the content description accessibility services get for the row of {@code key}. */
    private @Nullable CharSequence getRowAccessibilityLabel(String key) {
        RecyclerView listView = mMainSettings.getListView();
        int position =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> {
                            PreferenceGroupAdapter adapter =
                                    (PreferenceGroupAdapter) listView.getAdapter();
                            int adapterPosition =
                                    adapter.getPreferenceAdapterPosition(
                                            mMainSettings.findPreference(key));
                            listView.scrollToPosition(adapterPosition);
                            return adapterPosition;
                        });
        // scrollToPosition() lays out asynchronously, so wait for the row to be bound.
        CriteriaHelper.pollUiThread(
                () -> listView.findViewHolderForAdapterPosition(position) != null);
        return ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    RecyclerView.ViewHolder holder =
                            listView.findViewHolderForAdapterPosition(position);
                    Assert.assertNotNull(holder);
                    // Query the list's item delegate directly: RecyclerView only attaches it to
                    // rows while an accessibility service is enabled.
                    AccessibilityNodeInfoCompat info = AccessibilityNodeInfoCompat.obtain();
                    listView.getCompatAccessibilityDelegate()
                            .getItemDelegate()
                            .onInitializeAccessibilityNodeInfo(holder.itemView, info);
                    return info.getContentDescription();
                });
    }

    @Test
    @SmallTest
    @EnableFeatures(ChromeFeatureList.SETTINGS_IA_REORGANIZATION)
    public void testSettingsIaReorganization_rowsHaveSummaries() {
        startSettings();

        Assert.assertEquals(
                mMainSettings.getString(R.string.prefs_summary_privacy),
                mMainSettings.findPreference(MainSettings.PREF_PRIVACY).getSummary().toString());
        Assert.assertEquals(
                mMainSettings.getString(R.string.prefs_summary_languages),
                mMainSettings.findPreference(MainSettings.PREF_LANGUAGES).getSummary().toString());
        Assert.assertNull(mMainSettings.findPreference(MainSettings.PREF_DOWNLOADS).getSummary());
    }

    @Test
    @SmallTest
    @EnableFeatures(ChromeFeatureList.SETTINGS_IA_REORGANIZATION + ":arm/direction_3")
    public void testSettingsIaReorganizationDirection3_noPrivacySummary() {
        startSettings();

        // Direction 3 keeps safety check on the top level, so privacy and security doesn't list it.
        Assert.assertNull(mMainSettings.findPreference(MainSettings.PREF_PRIVACY).getSummary());
        Assert.assertEquals(
                mMainSettings.getString(R.string.prefs_summary_languages),
                mMainSettings.findPreference(MainSettings.PREF_LANGUAGES).getSummary().toString());
    }

    @Test
    @SmallTest
    @EnableFeatures(ChromeFeatureList.SETTINGS_IA_REORGANIZATION)
    public void testSettingsIaReorganization_valueSummariesAreKept() {
        Mockito.doReturn(true).when(mMockTemplateUrlService).isLoaded();
        configureMockSearchEngine();

        startSettings();

        Assert.assertEquals(
                SEARCH_ENGINE_SHORT_NAME,
                mMainSettings
                        .findPreference(MainSettings.PREF_SEARCH_ENGINE)
                        .getSummary()
                        .toString());
        // The homepage row isn't shown on every device, e.g. when it moves into appearance.
        Preference homepage = mMainSettings.findPreference(MainSettings.PREF_HOMEPAGE);
        if (homepage != null) {
            Assert.assertEquals(
                    mMainSettings.getString(R.string.text_on), homepage.getSummary().toString());
        }
    }

    @Test
    @SmallTest
    @DisableFeatures(ChromeFeatureList.SETTINGS_IA_REORGANIZATION)
    public void testSettingsIaReorganizationDisabled_noRowSummaries() {
        startSettings();

        Assert.assertNull(mMainSettings.findPreference(MainSettings.PREF_PRIVACY).getSummary());
        Assert.assertNull(mMainSettings.findPreference(MainSettings.PREF_LANGUAGES).getSummary());
    }

    @Test
    @SmallTest
    @EnableFeatures(ChromeFeatureList.SETTINGS_IA_REORGANIZATION + ":arm/direction_1")
    public void testSettingsIaReorganization_direction1NestsSiteSettingsAndSafetyCheck() {
        startSettings();

        Assert.assertNull(mMainSettings.findPreference(MainSettings.PREF_CONTENT_SETTINGS));
        Assert.assertNull(mMainSettings.findPreference(MainSettings.PREF_SAFETY_HUB));
    }

    @Test
    @SmallTest
    @EnableFeatures(ChromeFeatureList.SETTINGS_IA_REORGANIZATION + ":arm/direction_2")
    public void testSettingsIaReorganization_direction2NestsSafetyCheck() {
        startSettings();

        assertSectionId(
                SettingsIaArmHelper.GROUP_SAFETY_AND_PROTECTION,
                MainSettings.PREF_CONTENT_SETTINGS);
        Assert.assertNull(mMainSettings.findPreference(MainSettings.PREF_SAFETY_HUB));
    }

    @Test
    @SmallTest
    @EnableFeatures(ChromeFeatureList.SETTINGS_IA_REORGANIZATION + ":arm/direction_3")
    public void testSettingsIaReorganization_direction3KeepsSiteSettingsAndSafetyCheck() {
        startSettings();

        assertSectionId(
                SettingsIaArmHelper.GROUP_SAFETY_AND_PROTECTION,
                MainSettings.PREF_CONTENT_SETTINGS);
        if (!DeviceInfo.isAutomotive()) {
            assertSectionId(
                    SettingsIaArmHelper.GROUP_SAFETY_AND_PROTECTION, MainSettings.PREF_SAFETY_HUB);
        }
    }

    @Test
    @SmallTest
    @DisableFeatures(ChromeFeatureList.SETTINGS_IA_REORGANIZATION)
    public void testSettingsIaReorganizationDisabled_keepsHeadersAndNoGroups() {
        startSettings();

        Assert.assertNotNull(mMainSettings.findPreference(MainSettings.PREF_BASICS_SECTION));
        Assert.assertNotNull(mMainSettings.findPreference(ADVANCED_SECTION));
        Assert.assertNull(
                mMainSettings.getSectionId(
                        mMainSettings.findPreference(MainSettings.PREF_SEARCH_ENGINE)));
    }

    @Test
    @SmallTest
    @EnableFeatures(ChromeFeatureList.SETTINGS_IA_REORGANIZATION)
    public void testSettingsIaReorganization_rowLayoutsAndHeights() {
        when(mMockTemplateUrlService.isLoaded()).thenReturn(true);
        configureMockSearchEngine();
        startSettings();

        Assert.assertEquals(
                R.layout.settings_ia_preference,
                mMainSettings.findPreference(MainSettings.PREF_PRIVACY).getLayoutResource());
        Assert.assertEquals(
                R.layout.settings_ia_preference,
                mMainSettings
                        .findPreference(MainSettings.PREF_AUTOFILL_AND_PASSWORDS)
                        .getLayoutResource());
        Assert.assertEquals(
                R.layout.settings_ia_preference,
                mMainSettings.findPreference(MainSettings.PREF_SEARCH_ENGINE).getLayoutResource());
        Assert.assertEquals(
                R.layout.settings_ia_preference,
                mMainSettings
                        .findPreference(MainSettings.PREF_GOOGLE_SERVICES)
                        .getLayoutResource());

        int expectedPadding =
                mMainSettings
                        .getResources()
                        .getDimensionPixelSize(R.dimen.settings_ia_row_vertical_padding);
        int expectedSingleLineHeight =
                mMainSettings
                        .getResources()
                        .getDimensionPixelSize(R.dimen.settings_ia_row_single_line_min_height);
        int expectedTwoLineHeight =
                2 * expectedPadding
                        + mMainSettings
                                .getResources()
                                .getDimensionPixelSize(R.dimen.settings_ia_row_title_min_height)
                        + mMainSettings
                                .getResources()
                                .getDimensionPixelSize(R.dimen.settings_ia_row_summary_min_height);

        View singleLineRow = getBoundRowView(MainSettings.PREF_DOWNLOADS);
        Assert.assertEquals(expectedPadding, singleLineRow.getPaddingTop());
        Assert.assertEquals(expectedPadding, singleLineRow.getPaddingBottom());
        Assert.assertEquals(expectedSingleLineHeight, singleLineRow.getHeight());

        View twoLineRow = getBoundRowView(MainSettings.PREF_SEARCH_ENGINE);
        Assert.assertEquals(expectedPadding, twoLineRow.getPaddingTop());
        Assert.assertEquals(expectedPadding, twoLineRow.getPaddingBottom());
        Assert.assertEquals(expectedTwoLineHeight, twoLineRow.getHeight());
    }

    @Test
    @SmallTest
    @DisableFeatures(ChromeFeatureList.SETTINGS_IA_REORGANIZATION)
    public void testSettingsIaReorganizationDisabled_keepsLegacyRowLayouts() {
        startSettings();

        Assert.assertNotEquals(
                R.layout.settings_ia_preference,
                mMainSettings.findPreference(MainSettings.PREF_PRIVACY).getLayoutResource());
        Assert.assertNotEquals(
                R.layout.settings_ia_preference,
                mMainSettings
                        .findPreference(MainSettings.PREF_AUTOFILL_AND_PASSWORDS)
                        .getLayoutResource());
        Assert.assertNotEquals(
                R.layout.settings_ia_preference,
                mMainSettings.findPreference(MainSettings.PREF_SEARCH_ENGINE).getLayoutResource());
        Assert.assertNotEquals(
                R.layout.settings_ia_preference,
                mMainSettings
                        .findPreference(MainSettings.PREF_GOOGLE_SERVICES)
                        .getLayoutResource());
    }

    /** Scrolls to the row for {@code key} and returns its laid-out itemView. */
    private View getBoundRowView(String key) {
        RecyclerView listView = mMainSettings.getListView();
        int position =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> {
                            PreferenceGroupAdapter adapter =
                                    (PreferenceGroupAdapter) listView.getAdapter();
                            int adapterPosition =
                                    adapter.getPreferenceAdapterPosition(
                                            mMainSettings.findPreference(key));
                            listView.scrollToPosition(adapterPosition);
                            return adapterPosition;
                        });
        CriteriaHelper.pollUiThread(
                () -> {
                    RecyclerView.ViewHolder holder =
                            listView.findViewHolderForAdapterPosition(position);
                    return holder != null && holder.itemView.getHeight() > 0;
                });
        return ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    RecyclerView.ViewHolder holder =
                            listView.findViewHolderForAdapterPosition(position);
                    Assert.assertNotNull(holder);
                    return holder.itemView;
                });
    }

    /** Returns the keys of the visible rows other than the promo card and search header. */
    private List<String> getVisibleGroupedKeysInOrder() {
        List<Preference> prefs = new ArrayList<>();
        PreferenceScreen screen = mMainSettings.getPreferenceScreen();
        for (int i = 0; i < screen.getPreferenceCount(); ++i) {
            Preference pref = screen.getPreference(i);
            String key = pref.getKey();
            if (!pref.isVisible()
                    || MainSettings.PREF_SETTINGS_PROMO_CARD.equals(key)
                    || MainSettings.PREF_SEARCH_HEADER.equals(key)) {
                continue;
            }
            Assert.assertNotNull(
                    "Row should be in a group: " + key, mMainSettings.getSectionId(pref));
            prefs.add(pref);
        }
        prefs.sort((a, b) -> Integer.compare(a.getOrder(), b.getOrder()));
        List<String> keys = new ArrayList<>();
        for (Preference pref : prefs) keys.add(pref.getKey());
        return keys;
    }

    private void assertSectionId(String expectedSectionId, String key) {
        Preference preference = mMainSettings.findPreference(key);
        Assert.assertNotNull("Preference should exist: " + key, preference);
        Assert.assertEquals(
                "Unexpected section for " + key,
                expectedSectionId,
                mMainSettings.getSectionId(preference));
    }

    @Test
    @SmallTest
    public void testConsistentOrder() {
        startSettings();
        @Nullable Preference prevPref = null;
        for (int i = 0; i < mMainSettings.getPreferenceScreen().getPreferenceCount(); ++i) {
            Preference pref = mMainSettings.getPreferenceScreen().getPreference(i);
            if (!pref.isShown()) { // Skip invisible prefs.
                continue;
            }
            if (prevPref == null) { // Skip first pref.
                prevPref = pref;
                continue;
            }
            assertTrue(
                    prevPref.getTitle() + " should precede " + pref.getTitle(),
                    pref.getOrder() > prevPref.getOrder());
        }
    }

    @Test
    @LargeTest
    @Feature({"Sync"})
    @Restriction(DeviceFormFactor.PHONE_OR_TABLET)
    public void testPressingSignOut() {
        CoreAccountInfo accountInfo = mSyncTestRule.setUpAccountAndSignInForTesting();

        startSettings();

        onView(
                        allOf(
                                withText(accountInfo.getEmail()),
                                isDescendantOfA(withId(R.id.preferences_header))))
                .perform(click());
        onView(allOf(withId(R.id.recycler_view), isDescendantOfA(withId(R.id.preferences_detail))))
                .perform(RecyclerViewActions.scrollToLastPosition());
        onView(withText(R.string.sign_out)).perform(click());
        Assert.assertNull(mSyncTestRule.getSigninTestRule().getPrimaryAccount());

        Activity activity = mSettingsTestRule.getActivity();
        final String expectedSnackbarMessage =
                activity.getString(R.string.sign_out_snackbar_message);
        CriteriaHelper.pollUiThread(
                () -> {
                    SnackbarManager snackbarManager =
                            ((SnackbarManager.SnackbarManageable) activity).getSnackbarManager();
                    Criteria.checkThat(snackbarManager.isShowing(), Matchers.is(true));
                    TextView snackbarMessage = activity.findViewById(R.id.snackbar_message);
                    Criteria.checkThat(snackbarMessage, Matchers.notNullValue());
                    Criteria.checkThat(
                            snackbarMessage.getText().toString(),
                            Matchers.is(expectedSnackbarMessage));
                });
    }

    @Test
    @LargeTest
    @Feature({"Sync"})
    @Restriction(DeviceFormFactor.DESKTOP)
    public void testPressingSignOut_desktopSignOut() {
        CoreAccountInfo accountInfo = mSyncTestRule.setUpAccountAndSignInForTesting();

        startSettings();

        onView(
                        allOf(
                                withText(accountInfo.getEmail()),
                                isDescendantOfA(withId(R.id.preferences_header))))
                .perform(click());
        onView(allOf(withId(R.id.recycler_view), isDescendantOfA(withId(R.id.preferences_detail))))
                .perform(RecyclerViewActions.scrollToLastPosition());
        onView(withText(R.string.manage_sync_settings_sign_out_of_chrome)).perform(click());
        onView(withText(R.string.sign_out)).inRoot(isDialog()).perform(click());
        Assert.assertNull(mSyncTestRule.getSigninTestRule().getPrimaryAccount());

        Activity activity = mSettingsTestRule.getActivity();
        final String expectedSnackbarMessage =
                activity.getString(R.string.sign_out_snackbar_message);
        CriteriaHelper.pollUiThread(
                () -> {
                    SnackbarManager snackbarManager =
                            ((SnackbarManager.SnackbarManageable) activity).getSnackbarManager();
                    Criteria.checkThat(snackbarManager.isShowing(), Matchers.is(true));
                    TextView snackbarMessage = activity.findViewById(R.id.snackbar_message);
                    Criteria.checkThat(snackbarMessage, Matchers.notNullValue());
                    Criteria.checkThat(
                            snackbarMessage.getText().toString(),
                            Matchers.is(expectedSnackbarMessage));
                });
    }

    @Test
    @LargeTest
    @Feature({"Sync"})
    @Policies.Add(@Policies.Item(key = "SyncDisabled", string = "true"))
    @Restriction(DeviceFormFactor.PHONE_OR_TABLET)
    public void testPressingSignOutSyncDisabled() {
        CoreAccountInfo accountInfo = mSyncTestRule.setUpAccountAndSignInWithoutWaitingForTesting();

        startSettings();

        onView(
                        allOf(
                                withText(accountInfo.getEmail()),
                                isDescendantOfA(withId(R.id.preferences_header))))
                .perform(click());
        onView(allOf(withId(R.id.recycler_view), isDescendantOfA(withId(R.id.preferences_detail))))
                .perform(RecyclerViewActions.scrollToLastPosition());
        onView(withText(R.string.sign_out)).perform(click());
        Assert.assertNull(mSyncTestRule.getSigninTestRule().getPrimaryAccount());

        Activity activity = mSettingsTestRule.getActivity();
        final String expectedSnackbarMessage =
                activity.getString(
                        R.string.account_settings_sign_out_snackbar_message_sync_disabled);
        CriteriaHelper.pollUiThread(
                () -> {
                    SnackbarManager snackbarManager =
                            ((SnackbarManager.SnackbarManageable) activity).getSnackbarManager();
                    Criteria.checkThat(snackbarManager.isShowing(), Matchers.is(true));
                    TextView snackbarMessage = activity.findViewById(R.id.snackbar_message);
                    Criteria.checkThat(snackbarMessage, Matchers.notNullValue());
                    Criteria.checkThat(
                            snackbarMessage.getText().toString(),
                            Matchers.is(expectedSnackbarMessage));
                });
    }

    @Test
    @LargeTest
    @Feature({"Sync"})
    @Policies.Add(@Policies.Item(key = "SyncDisabled", string = "true"))
    @Restriction(DeviceFormFactor.DESKTOP)
    public void testPressingSignOutSyncDisabled_desktopSignOut() {
        CoreAccountInfo accountInfo = mSyncTestRule.setUpAccountAndSignInWithoutWaitingForTesting();

        startSettings();

        onView(
                        allOf(
                                withText(accountInfo.getEmail()),
                                isDescendantOfA(withId(R.id.preferences_header))))
                .perform(click());
        onView(allOf(withId(R.id.recycler_view), isDescendantOfA(withId(R.id.preferences_detail))))
                .perform(RecyclerViewActions.scrollToLastPosition());
        onView(withText(R.string.manage_sync_settings_sign_out_of_chrome)).perform(click());
        onView(withText(R.string.sign_out)).inRoot(isDialog()).perform(click());
        Assert.assertNull(mSyncTestRule.getSigninTestRule().getPrimaryAccount());

        Activity activity = mSettingsTestRule.getActivity();
        final String expectedSnackbarMessage =
                activity.getString(
                        R.string.account_settings_sign_out_snackbar_message_sync_disabled);
        CriteriaHelper.pollUiThread(
                () -> {
                    SnackbarManager snackbarManager =
                            ((SnackbarManager.SnackbarManageable) activity).getSnackbarManager();
                    Criteria.checkThat(snackbarManager.isShowing(), Matchers.is(true));
                    TextView snackbarMessage = activity.findViewById(R.id.snackbar_message);
                    Criteria.checkThat(snackbarMessage, Matchers.notNullValue());
                    Criteria.checkThat(
                            snackbarMessage.getText().toString(),
                            Matchers.is(expectedSnackbarMessage));
                });
    }

    @Test
    @MediumTest
    public void testSignInRowLaunchesSignInFlowForSignedOutAccounts_legacy() {
        FeatureOverrides.disable(SigninFeatures.ENABLE_ACTIVITYLESS_SIGNIN_ALL_ENTRY_POINT);
        mSyncTestRule.addAccount(TestAccounts.ACCOUNT1);
        startSettings();

        onView(allOf(withId(R.id.recycler_view), isDescendantOfA(withId(R.id.preferences_header))))
                .perform(scrollTo(hasDescendant(withText(R.string.signin_settings_title))));
        onView(withText(R.string.signin_settings_subtitle)).check(matches(isDisplayed()));
        onView(withText(R.string.signin_settings_title)).perform(click());

        ArgumentCaptor<BottomSheetSigninAndHistorySyncConfig> configCaptor =
                ArgumentCaptor.forClass(BottomSheetSigninAndHistorySyncConfig.class);
        verify(mSigninAndHistorySyncActivityLauncher)
                .createBottomSheetSigninIntentOrShowErrorLegacy(
                        any(Context.class),
                        any(Profile.class),
                        configCaptor.capture(),
                        eq(SigninAccessPoint.SETTINGS));
        BottomSheetSigninAndHistorySyncConfig config = configCaptor.getValue();
        assertEquals(NoAccountSigninMode.BOTTOM_SHEET, config.noAccountSigninMode);
        assertEquals(
                WithAccountSigninMode.DEFAULT_ACCOUNT_BOTTOM_SHEET, config.withAccountSigninMode);
        assertEquals(HistorySyncConfig.OptInMode.OPTIONAL, config.historyOptInMode);
        assertNull(config.selectedCoreAccountId);
    }

    @Test
    @MediumTest
    public void testSignInRowLaunchesSignInFlowForSignedOutAccounts() {
        FeatureOverrides.enable(SigninFeatures.ENABLE_ACTIVITYLESS_SIGNIN_ALL_ENTRY_POINT);
        startSettings();

        onView(allOf(withId(R.id.recycler_view), isDescendantOfA(withId(R.id.preferences_header))))
                .perform(scrollTo(hasDescendant(withText(R.string.signin_settings_title))));
        onView(withText(R.string.signin_settings_subtitle)).check(matches(isDisplayed()));
        onView(withText(R.string.signin_settings_title)).perform(click());

        verify(mSigninCoordinator)
                .startSigninFlow(any(BottomSheetSigninAndHistorySyncConfig.class));
        verify(mSigninAndHistorySyncActivityLauncher, never())
                .createBottomSheetSigninIntentOrShowErrorLegacy(
                        any(Activity.class),
                        any(Profile.class),
                        any(BottomSheetSigninAndHistorySyncConfig.class),
                        any(Integer.class));
    }

    @Test
    @MediumTest
    @EnableFeatures(SigninFeatures.DISABLE_ADD_ACCOUNT_WHEN_RESTRICTED)
    public void testSignInRowNotShownWhenNoAccountsAndAddingBlocked() {
        mSyncTestRule.getSigninTestRule().setAddingAccountsAllowed(false);

        startSettings();

        assertNull(mMainSettings.findPreference(MainSettings.PREF_SIGN_IN));
    }

    @Test
    @MediumTest
    @EnableFeatures(SigninFeatures.DISABLE_ADD_ACCOUNT_WHEN_RESTRICTED)
    public void testSignInRowShownWhenAccountOnDeviceAndAddingBlocked() {
        final SigninTestRule signinTestRule = mSyncTestRule.getSigninTestRule();
        signinTestRule.setAddingAccountsAllowed(false);
        signinTestRule.addAccount(TestAccounts.ACCOUNT1);

        startSettings();

        assertSettingsExists(MainSettings.PREF_SIGN_IN, /* settingsFragmentClass= */ null);
    }

    // Tests that no alert icon is visible if there are no identity errors.
    @Test
    @SmallTest
    // Specifies the test to run only with the GMS Core version greater than or equal to 24w15 which
    // is the min version that supports split stores UPM backend, to avoid
    // UserActionableError.NEEDS_UPM_BACKEND_UPGRADE.
    @Restriction(GmsCoreVersionRestriction.RESTRICTION_TYPE_VERSION_GE_24W15)
    public void testSigninRowShowsNoAlertWhenNoIdentityErrors() {
        // Sign-in and open settings.
        mSyncTestRule.setUpAccountAndSignInForTesting();
        startSettings();

        assertSettingsExists(MainSettings.PREF_SIGN_IN, ManageSyncSettings.class);
        onView(allOf(withId(R.id.alert_icon), isDisplayed())).check(doesNotExist());
    }

    // Tests that an alert icon is shown on the account row in case of an identity error for a
    // signed-in non-syncing user.
    @Test
    @SmallTest
    public void testSigninRowShowsAlertForIdentityErrors() {
        FakeSyncServiceImpl fakeSyncService =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> {
                            FakeSyncServiceImpl fakeSyncServiceImpl = new FakeSyncServiceImpl();
                            SyncServiceFactory.setInstanceForTesting(fakeSyncServiceImpl);
                            return fakeSyncServiceImpl;
                        });
        // Fake an identity error.
        fakeSyncService.setRequiresClientUpgrade(true);
        // Sign in and open settings.
        mSyncTestRule.setUpAccountAndSignInForTesting();
        startSettings();

        assertSettingsExists(MainSettings.PREF_SIGN_IN, ManageSyncSettings.class);
        onView(allOf(withId(R.id.alert_icon), isDisplayed())).check(matches(isDisplayed()));
    }

    @Test
    @SmallTest
    @DisableFeatures({
        SigninFeatures.MAKE_IDENTITY_MANAGER_SOURCE_OF_ACCOUNTS,
        SigninFeatures.MAKE_IDENTITY_MANAGER_SOURCE_OF_ACCOUNTS_PART2,
    })
    public void testSigninRowUpdatesOnAccountRemoval_legacy() {
        verifySigninRowUpdatesOnAccountRemoval();
    }

    @Test
    @SmallTest
    @EnableFeatures({
        SigninFeatures.MAKE_IDENTITY_MANAGER_SOURCE_OF_ACCOUNTS,
        SigninFeatures.MAKE_IDENTITY_MANAGER_SOURCE_OF_ACCOUNTS_PART2,
    })
    public void testSigninRowUpdatesOnAccountRemoval() {
        verifySigninRowUpdatesOnAccountRemoval();
    }

    @Test
    @SmallTest
    public void testSigninRowUpdatesWhenSignInAllowedChanges() {
        startSettings();
        final SignInPreference signInPreference =
                mMainSettings.findPreference(MainSettings.PREF_SIGN_IN);
        assertNotNull(signInPreference);
        final PrefService prefService =
                ThreadUtils.runOnUiThreadBlocking(() -> UserPrefs.get(mMainSettings.getProfile()));
        final Matcher<View> signInRowTitleMatcher =
                allOf(
                        withText(R.string.signin_settings_title),
                        isDescendantOfA(withId(R.id.preferences_header)));
        final Matcher<View> signInRowSubtitleMatcher =
                allOf(
                        withText(R.string.signin_settings_subtitle),
                        isDescendantOfA(withId(R.id.preferences_header)));

        // The "Sign in" row is initially shown.
        assertTrue(ThreadUtils.runOnUiThreadBlocking(signInPreference::isVisible));
        waitForView(signInRowTitleMatcher);
        onView(signInRowSubtitleMatcher).check(matches(isDisplayed()));

        try {
            // Disabling sign-in triggers onSignInAllowedChanged() and hides the row.
            ThreadUtils.runOnUiThreadBlocking(
                    () -> prefService.setBoolean(Pref.SIGNIN_ALLOWED, false));

            CriteriaHelper.pollUiThread(() -> !signInPreference.isVisible());
            waitForNoView(signInRowTitleMatcher);

            // Re-enabling sign-in triggers onSignInAllowedChanged() and shows the row again.
            ThreadUtils.runOnUiThreadBlocking(
                    () -> prefService.setBoolean(Pref.SIGNIN_ALLOWED, true));

            CriteriaHelper.pollUiThread(signInPreference::isVisible);
            waitForView(signInRowTitleMatcher);
            onView(signInRowSubtitleMatcher).check(matches(isDisplayed()));
        } finally {
            ThreadUtils.runOnUiThreadBlocking(() -> prefService.clearPref(Pref.SIGNIN_ALLOWED));
        }
    }

    // Tests that the account row shows the AI tier ring for an eligible account.
    @Test
    @SmallTest
    @EnableFeatures({
        SigninFeatures.ENABLE_AI_SUBSCRIPTION_AVATAR_RING,
        SigninFeatures.AI_SUBSCRIPTION_AVATAR_RING_FOLLOWUP
    })
    // Avoids UserActionableError.NEEDS_UPM_BACKEND_UPGRADE, which would hide the ring.
    @Restriction(GmsCoreVersionRestriction.RESTRICTION_TYPE_VERSION_GE_24W15)
    @RequiresRestart(
            "SigninManagerImpl only observes the AccountManagerFacade installed for the first test"
                    + " of a batched process, so accounts added later are never seeded into native")
    public void testSigninRowShowsAiTierRing() {
        setEligibleAiSubscriptionTier();
        CoreAccountInfo accountInfo = mSyncTestRule.setUpAccountAndSignInForTesting();
        startSettings();

        Assert.assertTrue(signinRowHasAiTierRing(accountInfo));
        // Screen readers also read the membership.
        String description =
                mMainSettings.getString(
                        R.string.settings_account_row_description_with_membership,
                        TestAccounts.ACCOUNT1.getFullName(),
                        TestAccounts.ACCOUNT1.getEmail());
        // The Account page, shown next to Main Settings on large screens, can have the same text.
        onView(
                        allOf(
                                withContentDescription(description),
                                isDescendantOfA(withId(R.id.preferences_header))))
                .check(matches(isDisplayed()));
    }

    // Tests that screen readers read the email only once for an account without a name, whose
    // account row shows the email as both its title and summary.
    @Test
    @SmallTest
    @EnableFeatures({
        SigninFeatures.ENABLE_AI_SUBSCRIPTION_AVATAR_RING,
        SigninFeatures.AI_SUBSCRIPTION_AVATAR_RING_FOLLOWUP
    })
    // Avoids UserActionableError.NEEDS_UPM_BACKEND_UPGRADE, which would hide the ring.
    @Restriction(GmsCoreVersionRestriction.RESTRICTION_TYPE_VERSION_GE_24W15)
    @RequiresRestart(
            "SigninManagerImpl only observes the AccountManagerFacade installed for the first test"
                    + " of a batched process, so accounts added later are never seeded into native")
    public void testSigninRowDescriptionReadsEmailOnceWithoutName() {
        setEligibleAiSubscriptionTier();
        AccountInfo accountInfo = TestAccounts.TEST_ACCOUNT_NO_NAME;
        mSyncTestRule.getSigninTestRule().addAccountThenSignin(accountInfo);
        startSettings();

        CriteriaHelper.pollInstrumentationThread(() -> signinRowHasAiTierRing(accountInfo));
        String description =
                mMainSettings.getString(
                        R.string.settings_account_row_description_single_line_with_membership,
                        accountInfo.getEmail());
        onView(
                        allOf(
                                withContentDescription(description),
                                isDescendantOfA(withId(R.id.preferences_header))))
                .check(matches(isDisplayed()));
    }

    // Tests that the account row shows no AI tier ring while it shows an identity error.
    @Test
    @SmallTest
    @EnableFeatures({
        SigninFeatures.ENABLE_AI_SUBSCRIPTION_AVATAR_RING,
        SigninFeatures.AI_SUBSCRIPTION_AVATAR_RING_FOLLOWUP
    })
    @RequiresRestart(
            "SigninManagerImpl only observes the AccountManagerFacade installed for the first test"
                    + " of a batched process, so accounts added later are never seeded into native")
    public void testSigninRowShowsNoAiTierRingForIdentityErrors() {
        setEligibleAiSubscriptionTier();
        FakeSyncServiceImpl fakeSyncService =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> {
                            FakeSyncServiceImpl fakeSyncServiceImpl = new FakeSyncServiceImpl();
                            SyncServiceFactory.setInstanceForTesting(fakeSyncServiceImpl);
                            return fakeSyncServiceImpl;
                        });
        // Fake an identity error.
        fakeSyncService.setRequiresClientUpgrade(true);
        CoreAccountInfo accountInfo = mSyncTestRule.setUpAccountAndSignInForTesting();
        startSettings();

        onView(allOf(withId(R.id.alert_icon), isDisplayed())).check(matches(isDisplayed()));
        Assert.assertFalse(signinRowHasAiTierRing(accountInfo));
        // Without the ring, screen readers read the title and summary, without the membership.
        String description =
                mMainSettings.getString(
                        R.string.settings_account_row_description_with_membership,
                        TestAccounts.ACCOUNT1.getFullName(),
                        TestAccounts.ACCOUNT1.getEmail());
        onView(
                        allOf(
                                withContentDescription(description),
                                isDescendantOfA(withId(R.id.preferences_header))))
                .check(doesNotExist());
    }

    // Tests that the account row shows the AI tier ring again after the identity error is fixed on
    // the Account page.
    @Test
    @MediumTest
    @EnableFeatures({
        SigninFeatures.ENABLE_AI_SUBSCRIPTION_AVATAR_RING,
        SigninFeatures.AI_SUBSCRIPTION_AVATAR_RING_FOLLOWUP
    })
    @RequiresRestart(
            "SigninManagerImpl only observes the AccountManagerFacade installed for the first test"
                    + " of a batched process, so accounts added later are never seeded into native")
    public void testSigninRowShowsAiTierRingAfterIdentityErrorIsFixedOnAccountPage() {
        setEligibleAiSubscriptionTier();
        FakeSyncServiceImpl fakeSyncService =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> {
                            FakeSyncServiceImpl fakeSyncServiceImpl = new FakeSyncServiceImpl();
                            SyncServiceFactory.setInstanceForTesting(fakeSyncServiceImpl);
                            return fakeSyncServiceImpl;
                        });
        // Fake an identity error.
        fakeSyncService.setRequiresClientUpgrade(true);
        CoreAccountInfo accountInfo = mSyncTestRule.setUpAccountAndSignInForTesting();
        startSettings();
        Assert.assertFalse(signinRowHasAiTierRing(accountInfo));

        // Open the Account page, fix the error there and go back.
        onView(
                        allOf(
                                withText(accountInfo.getEmail()),
                                isDescendantOfA(withId(R.id.preferences_header))))
                .perform(click());
        fakeSyncService.setRequiresClientUpgrade(false);
        pressBack();

        onView(allOf(withId(R.id.alert_icon), isDisplayed())).check(doesNotExist());
        Assert.assertTrue(signinRowHasAiTierRing(accountInfo));
    }

    @Test
    @LargeTest
    @Feature({"RenderTest"})
    @EnableFeatures({
        SigninFeatures.ENABLE_AI_SUBSCRIPTION_AVATAR_RING,
        SigninFeatures.AI_SUBSCRIPTION_AVATAR_RING_FOLLOWUP
    })
    // Avoids UserActionableError.NEEDS_UPM_BACKEND_UPGRADE, which would hide the ring.
    @Restriction(GmsCoreVersionRestriction.RESTRICTION_TYPE_VERSION_GE_24W15)
    @RequiresRestart(
            "SigninManagerImpl only observes the AccountManagerFacade installed for the first test"
                    + " of a batched process, so accounts added later are never seeded into native")
    public void testRenderSigninRowWithAiTierRing() throws IOException {
        setEligibleAiSubscriptionTier();
        CoreAccountInfo accountInfo = mSyncTestRule.setUpAccountAndSignInForTesting();
        startSettings();
        waitForProfileData(accountInfo);
        Assert.assertTrue(signinRowHasAiTierRing(accountInfo));

        renderSigninRow("main_settings_account_row_with_ai_tier_ring");
    }

    // Without a ring, the ring layout shows the avatar and the texts where the other layout does.
    @Test
    @LargeTest
    @Feature({"RenderTest"})
    @EnableFeatures({
        SigninFeatures.ENABLE_AI_SUBSCRIPTION_AVATAR_RING,
        SigninFeatures.AI_SUBSCRIPTION_AVATAR_RING_FOLLOWUP
    })
    // Avoids UserActionableError.NEEDS_UPM_BACKEND_UPGRADE, which would show the alert icon.
    @Restriction(GmsCoreVersionRestriction.RESTRICTION_TYPE_VERSION_GE_24W15)
    @RequiresRestart(
            "SigninManagerImpl only observes the AccountManagerFacade installed for the first test"
                    + " of a batched process, so accounts added later are never seeded into native")
    public void testRenderSigninRowInAiTierRingLayoutWithoutRing() throws IOException {
        CoreAccountInfo accountInfo = mSyncTestRule.setUpAccountAndSignInForTesting();
        startSettings();
        waitForProfileData(accountInfo);
        Assert.assertFalse(signinRowHasAiTierRing(accountInfo));

        renderSigninRow("main_settings_account_row_in_ai_tier_ring_layout_without_ring");
    }

    // The signed-out icon is padded by the ring padding, so it looks as in the other layout.
    @Test
    @LargeTest
    @Feature({"RenderTest"})
    @EnableFeatures({
        SigninFeatures.ENABLE_AI_SUBSCRIPTION_AVATAR_RING,
        SigninFeatures.AI_SUBSCRIPTION_AVATAR_RING_FOLLOWUP
    })
    public void testRenderSignedOutSigninRowInAiTierRingLayout() throws IOException {
        startSettings();

        renderSigninRow("main_settings_signed_out_account_row_in_ai_tier_ring_layout");
    }

    @Test
    @LargeTest
    @Feature({"RenderTest"})
    public void testRenderOnIdentityErrorForSignedInUsers() throws IOException {
        FakeSyncServiceImpl fakeSyncService =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> {
                            FakeSyncServiceImpl fakeSyncServiceImpl = new FakeSyncServiceImpl();
                            SyncServiceFactory.setInstanceForTesting(fakeSyncServiceImpl);
                            return fakeSyncServiceImpl;
                        });
        // Fake an identity error.
        fakeSyncService.setRequiresClientUpgrade(true);
        // Sign in and wait for sync machinery to be active.
        CoreAccountInfo accountInfo = mSyncTestRule.setUpAccountAndSignInForTesting();

        startSettings();

        // Population of profile data is flaky. Thus, wait till it's populated.
        // TODO(crbug.com/40944114): Check if there exists an alternate way out.
        SignInPreference signInPreference = mMainSettings.findPreference(MainSettings.PREF_SIGN_IN);
        CriteriaHelper.pollUiThread(
                () -> {
                    return signInPreference
                            .getProfileDataCache()
                            .hasProfileDataForTesting(accountInfo.getId());
                });

        // Wait for the default browser promo view to disappear to avoid flakiness due to race
        // conditions.
        waitForNoView(withId(R.id.promo_card_view));
        View view =
                mSettingsTestRule.getActivity().findViewById(android.R.id.content).getRootView();
        ChromeRenderTestRule.sanitize(view);
        mRenderTestRule.render(view, "main_settings_signed_in_identity_error");
    }

    @Test
    @SmallTest
    public void testSafeBrowsingSecuritySectionUiFlagOn() {
        startSettings();
        assertSettingsExists(MainSettings.PREF_PRIVACY, PrivacySettings.class);
        Assert.assertEquals(
                mMainSettings.getString(R.string.prefs_privacy_security),
                mMainSettings.findPreference(MainSettings.PREF_PRIVACY).getTitle().toString());
    }

    @Test
    @SmallTest
    @DisableFeatures(ChromeFeatureList.ANDROID_BOTTOM_BAR)
    public void testHomepageOff() {
        mHomepageTestRule.disableHomepageForTest();
        startSettings();

        // Verification for summary for the search engine and the homepage
        Assert.assertEquals(
                "Homepage summary is different than homepage state",
                mMainSettings.getString(R.string.text_off),
                mMainSettings.findPreference(MainSettings.PREF_HOMEPAGE).getSummary().toString());
    }

    /**
     * Regression test for crbug.com/559967063: the homepage summary must refresh while the main
     * settings page is visible, because in multi-column mode the homepage subpage is shown next to
     * it and toggling the homepage does not restart the main settings page.
     */
    @Test
    @SmallTest
    @DisableFeatures(ChromeFeatureList.ANDROID_BOTTOM_BAR)
    public void testHomepageSummaryUpdatesOnHomepageStateChange() {
        // Start with the homepage enabled.
        mHomepageTestRule.useDefaultHomepageForTest();
        startSettings();

        // The summary reflects the initial homepage state (on).
        Assert.assertEquals(
                "Homepage summary is different than homepage state",
                mMainSettings.getString(R.string.text_on),
                mMainSettings.findPreference(MainSettings.PREF_HOMEPAGE).getSummary().toString());

        // Simulate turning the homepage off from the homepage subpage.
        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        HomepageManager.getForProfileToken(
                                        ProfileTokenProvider.DEFAULT_PROFILE_TOKEN)
                                .setJavaPrefHomepageEnabled(false));

        // The summary updates without the main settings page being restarted.
        Assert.assertEquals(
                "Homepage summary did not update after the homepage was disabled",
                mMainSettings.getString(R.string.text_off),
                mMainSettings.findPreference(MainSettings.PREF_HOMEPAGE).getSummary().toString());

        // Simulate turning the homepage back on.
        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        HomepageManager.getForProfileToken(
                                        ProfileTokenProvider.DEFAULT_PROFILE_TOKEN)
                                .setJavaPrefHomepageEnabled(true));

        // The summary updates again.
        Assert.assertEquals(
                "Homepage summary did not update after the homepage was enabled",
                mMainSettings.getString(R.string.text_on),
                mMainSettings.findPreference(MainSettings.PREF_HOMEPAGE).getSummary().toString());
    }

    @Test
    @SmallTest
    @DisableFeatures(ChromeFeatureList.ANDROID_BOTTOM_BAR)
    public void testHomeButtonRemovalEnabled() {
        FeatureOverrides.newBuilder()
                .enable(ChromeFeatureList.HOME_BUTTON_REMOVAL)
                .param("remove_home_button_everywhere", true)
                .param("set_default_to_false_on_homepage_on_desktop", false)
                .apply();
        startSettings();

        // Verify UI removal
        Assert.assertNull(
                "Homepage preference should be removed when flag is on",
                mMainSettings.findPreference(MainSettings.PREF_HOMEPAGE));

        // Verify Search Index removal
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    MainSettings.SEARCH_INDEX_DATA_PROVIDER.updateDynamicPreferences(
                            mSettingsTestRule.getActivity(),
                            mSearchIndexDataMock,
                            mMainSettings.getProfile());
                });

        verify(mSearchIndexDataMock)
                .removeEntry(
                        MainSettings.SEARCH_INDEX_DATA_PROVIDER.getUniqueId(
                                MainSettings.PREF_HOMEPAGE));
    }

    @Test
    @SmallTest
    @DisableFeatures(ChromeFeatureList.ANDROID_BOTTOM_BAR)
    public void testHomeButtonRemovalDisabled() {
        FeatureOverrides.newBuilder()
                .enable(ChromeFeatureList.HOME_BUTTON_REMOVAL)
                .param("remove_home_button_everywhere", false)
                .apply();
        startSettings();

        // Verify UI visibility
        Assert.assertNotNull(
                "Homepage preference should be visible when flag is off",
                mMainSettings.findPreference(MainSettings.PREF_HOMEPAGE));

        // Verify Search Index (not removed)
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    MainSettings.SEARCH_INDEX_DATA_PROVIDER.updateDynamicPreferences(
                            mSettingsTestRule.getActivity(),
                            mSearchIndexDataMock,
                            mMainSettings.getProfile());
                });

        verify(mSearchIndexDataMock, never())
                .removeEntry(
                        MainSettings.SEARCH_INDEX_DATA_PROVIDER.getUniqueId(
                                MainSettings.PREF_HOMEPAGE));
    }

    @Test
    @SmallTest
    public void testSearchEngineDisabled() {
        Mockito.doReturn(false).when(mMockTemplateUrlService).isLoaded();
        configureMockSearchEngine();

        startSettings();
        Preference searchEngineSettings =
                assertSettingsExists(MainSettings.PREF_SEARCH_ENGINE, SearchEngineSettings.class);
        // Verification for summary for the search engine and the homepage
        Assert.assertFalse(
                "Search Engine preference should be disabled when service is not ready.",
                searchEngineSettings.isEnabled());
        Assert.assertTrue(
                "Search Engine preference should be disabled when service is not ready.",
                TextUtils.isEmpty(searchEngineSettings.getSummary()));
    }

    @Test
    @SmallTest
    public void testAccountManagementRowForChildAccountWithNonDisplayableAccountEmail()
            throws InterruptedException {
        startSettings();

        // Account set up.
        final SigninTestRule signinTestRule = mSyncTestRule.getSigninTestRule();
        AccountInfo accountInfo =
                signinTestRule.addChildTestAccountThenWaitForSignin(
                        new AccountCapabilitiesBuilder().setCanHaveEmailAddressDisplayed(false));

        // Force update the preference so that NON_DISPLAYABLE_EMAIL_ACCOUNT_CAPABILITIES is
        // actually utilized. This is to replicate downstream implementation behavior, where
        // checkIfDisplayableEmailAddress() differs.
        SignInPreference signInPreference = mMainSettings.findPreference(MainSettings.PREF_SIGN_IN);
        CriteriaHelper.pollUiThread(
                () -> {
                    return !signInPreference
                            .getProfileDataCache()
                            .getById(accountInfo.getId())
                            .hasDisplayableEmailAddress();
                });
        ThreadUtils.runOnUiThreadBlocking(signInPreference::syncStateChanged);

        onView(
                        allOf(
                                withText(accountInfo.getFullName()),
                                isDescendantOfA(withId(R.id.preferences_header)),
                                isDisplayed()))
                .check(matches(isDisplayed()));
        onView(withText(accountInfo.getEmail())).check(doesNotExist());
    }

    @Test
    @SmallTest
    public void testAccountManagementRowForChildAccountWithNonDisplayableEmailWithEmptyDisplayName()
            throws InterruptedException {
        startSettings();

        // Account set up.
        // If both fullName and givenName are empty, accountCapabilities is ignored.
        final SigninTestRule signinTestRule = mSyncTestRule.getSigninTestRule();
        AccountInfo accountInfo = TestAccounts.CHILD_ACCOUNT_NON_DISPLAYABLE_EMAIL_AND_NO_NAME;
        signinTestRule.addAccount(accountInfo);
        // Child accounts are signed-in automatically in the background.
        signinTestRule.waitForSignin(accountInfo);

        SignInPreference signInPreference = mMainSettings.findPreference(MainSettings.PREF_SIGN_IN);
        CriteriaHelper.pollUiThread(
                () -> {
                    return !signInPreference
                            .getProfileDataCache()
                            .getById(
                                    TestAccounts.CHILD_ACCOUNT_NON_DISPLAYABLE_EMAIL_AND_NO_NAME
                                            .getId())
                            .hasDisplayableEmailAddress();
                });
        ThreadUtils.runOnUiThreadBlocking(signInPreference::syncStateChanged);

        onView(withText(TestAccounts.CHILD_ACCOUNT_NON_DISPLAYABLE_EMAIL_AND_NO_NAME.getEmail()))
                .check(doesNotExist());
        onView(
                        allOf(
                                withText(R.string.default_google_account_username),
                                isDescendantOfA(withId(R.id.preferences_header)),
                                isDisplayed()))
                .check(matches(isDisplayed()));
    }

    @Test
    @SmallTest
    public void testRemoveSettings() {
        DeveloperSettings.setIsEnabledForTests(false);
        startSettings();
        Assert.assertNull(
                "Preference should be disabled: " + MainSettings.PREF_DEVELOPER,
                mMainSettings.findPreference(MainSettings.PREF_DEVELOPER));
    }

    @Test
    @SmallTest
    public void testTabsSettingsOn() {
        startSettings();
        assertSettingsExists(MainSettings.PREF_TABS, TabsSettings.class);
    }

    @Test
    @SmallTest
    public void testTtcSettingsShownWhenTtcIsAvailable() {
        FeatureOverrides.enable(ChromeFeatureList.TTC);
        TtcKeyedService service = Mockito.mock(TtcKeyedService.class);
        when(service.isEnabled()).thenReturn(true);
        // The settings activity opens with the last used regular profile.
        Profile profile =
                ThreadUtils.runOnUiThreadBlocking(ProfileManager::getLastUsedRegularProfile);
        TtcKeyedServiceFactory.setForTesting(profile, service);

        startSettings();

        assertSettingsExists(MainSettings.PREF_TTC, TtcSettings.class);

        updateSearchIndex();
        verify(mSearchIndexDataMock, never())
                .removeEntry(
                        MainSettings.SEARCH_INDEX_DATA_PROVIDER.getUniqueId(MainSettings.PREF_TTC));
    }

    @Test
    @SmallTest
    public void testTtcSettingsHiddenWhenTtcIsUnavailable() {
        FeatureOverrides.disable(ChromeFeatureList.TTC);

        startSettings();

        Assert.assertNull(
                "TTC settings should be hidden when TTC can't be used",
                mMainSettings.findPreference(MainSettings.PREF_TTC));

        updateSearchIndex();
        verify(mSearchIndexDataMock)
                .removeEntry(
                        MainSettings.SEARCH_INDEX_DATA_PROVIDER.getUniqueId(MainSettings.PREF_TTC));
    }

    @Test
    @SmallTest
    public void testNotificationSettings_launchesInNewTask() {
        Assume.assumeTrue(supportNotificationSettings());
        startSettings();

        // Stub the intent to open the notification settings page.
        ActivityResult intentResult = new ActivityResult(Activity.RESULT_OK, null);
        intending(hasAction(Settings.ACTION_APP_NOTIFICATION_SETTINGS)).respondWith(intentResult);

        onView(allOf(withId(R.id.recycler_view), isDescendantOfA(withId(R.id.preferences_header))))
                .perform(scrollTo(hasDescendant(withText(R.string.prefs_notifications))));
        onView(withText(R.string.prefs_notifications)).perform(click());

        // This is an instrumentation test, so it's hard to force device form factor. Instead,
        // we just check that the flag is set the way we expect it to be set.
        var flagMatcher =
                SettingsInTab.shouldOpenSettingsInTab()
                        ? hasFlag(Intent.FLAG_ACTIVITY_NEW_TASK)
                        : not(hasFlag(Intent.FLAG_ACTIVITY_NEW_TASK));
        intended(
                allOf(
                        hasAction(Settings.ACTION_APP_NOTIFICATION_SETTINGS),
                        hasExtra(
                                Settings.EXTRA_APP_PACKAGE,
                                ContextUtils.getApplicationContext().getPackageName()),
                        flagMatcher));
    }

    @Test
    @SmallTest
    @DisableFeatures(ChromeFeatureList.ANDROID_BOTTOM_BAR)
    public void testAndroidAddressBarFlagOn() {
        startSettings();
        // This setting should only appear for certain devices, even if the flag is enabled. Since
        // this is an instrumentation test there's not a good way to fake or force device
        // characteristics, so we just fork the test's behavior based on the eligibility state.
        boolean showSetting =
                !DeviceInfo.isAutomotive()
                        && (DeviceInfo.isFoldable()
                                || !DeviceFormFactor.isNonMultiDisplayContextOnTablet(
                                        mSettingsTestRule.getActivity()));
        if (!showSetting) {
            Assert.assertNull(
                    "Address Bar should not be shown for for ineligible devices",
                    mMainSettings.findPreference(MainSettings.PREF_ADDRESS_BAR));
        } else {
            assertSettingsExists(MainSettings.PREF_ADDRESS_BAR, AddressBarSettingsFragment.class);
            Assert.assertEquals(
                    mMainSettings.getString(R.string.address_bar_settings),
                    mMainSettings
                            .findPreference(MainSettings.PREF_ADDRESS_BAR)
                            .getTitle()
                            .toString());
        }
    }

    @Test
    @SmallTest
    @Restriction(DeviceFormFactor.PHONE)
    @EnableFeatures(ChromeFeatureList.ANDROID_BOTTOM_BAR)
    public void testToolbarSettingsMovedToAppearance() {
        Assume.assumeFalse(DeviceInfo.isAutomotive());
        startSettings();

        Assert.assertNull(mMainSettings.findPreference(MainSettings.PREF_ADDRESS_BAR));
        Assert.assertNull(mMainSettings.findPreference(MainSettings.PREF_HOMEPAGE));

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    MainSettings.SEARCH_INDEX_DATA_PROVIDER.updateDynamicPreferences(
                            mSettingsTestRule.getActivity(),
                            mSearchIndexDataMock,
                            mMainSettings.getProfile());
                });

        verify(mSearchIndexDataMock)
                .removeEntry(
                        MainSettings.SEARCH_INDEX_DATA_PROVIDER.getUniqueId(
                                MainSettings.PREF_ADDRESS_BAR));
        verify(mSearchIndexDataMock)
                .removeEntry(
                        MainSettings.SEARCH_INDEX_DATA_PROVIDER.getUniqueId(
                                MainSettings.PREF_HOMEPAGE));
    }

    @Test
    @SmallTest
    @Restriction(DeviceFormFactor.PHONE)
    @EnableFeatures(
            ChromeFeatureList.ANDROID_BOTTOM_BAR + ":move_toolbar_settings_to_appearance/false")
    public void testToolbarSettingsNotMovedToAppearanceWhenParamOff() {
        Assume.assumeFalse(DeviceInfo.isAutomotive());
        startSettings();

        assertSettingsExists(MainSettings.PREF_ADDRESS_BAR, AddressBarSettingsFragment.class);
        assertSettingsExists(MainSettings.PREF_HOMEPAGE, HomepageSettings.class);

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    MainSettings.SEARCH_INDEX_DATA_PROVIDER.updateDynamicPreferences(
                            mSettingsTestRule.getActivity(),
                            mSearchIndexDataMock,
                            mMainSettings.getProfile());
                });

        verify(mSearchIndexDataMock, never())
                .removeEntry(
                        MainSettings.SEARCH_INDEX_DATA_PROVIDER.getUniqueId(
                                MainSettings.PREF_ADDRESS_BAR));
        verify(mSearchIndexDataMock, never())
                .removeEntry(
                        MainSettings.SEARCH_INDEX_DATA_PROVIDER.getUniqueId(
                                MainSettings.PREF_HOMEPAGE));
    }

    @Test
    @SmallTest
    public void testDefaultBrowserPromoCard() throws InterruptedException {
        when(mTestTracker.shouldTriggerHelpUi(any())).thenReturn(true);
        TrackerFactory.setTrackerForTests(mTestTracker);
        when(mMockDefaultBrowserPromoUtils.shouldShowNonRoleManagerPromo(any())).thenReturn(true);
        DefaultBrowserPromoUtils.setInstanceForTesting(mMockDefaultBrowserPromoUtils);

        startSettings();
        Preference preference = mMainSettings.findPreference(MainSettings.PREF_SETTINGS_PROMO_CARD);
        Assert.assertNotNull("Settings promo preference should exist", preference);
    }

    @Test
    @SmallTest
    public void testDefaultBrowserSetting() {
        startSettings();
        Preference preference = mMainSettings.findPreference(MainSettings.PREF_DEFAULT_BROWSER);
        Assert.assertNotNull("Default Browser preference should exist", preference);
        Assert.assertTrue("Default Browser preference should be visible", preference.isVisible());

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    var indexProvider = MainSettings.SEARCH_INDEX_DATA_PROVIDER;
                    indexProvider.updateDynamicPreferences(
                            mSettingsTestRule.getActivity(),
                            mSearchIndexDataMock,
                            mMainSettings.getProfile());
                });

        // Verify that the preference is not removed from the index so that it remains searchable.
        verify(mSearchIndexDataMock, never())
                .removeEntry(
                        MainSettings.SEARCH_INDEX_DATA_PROVIDER.getUniqueId(
                                MainSettings.PREF_DEFAULT_BROWSER));
    }

    @Test
    @SmallTest
    @Policies.Add({@Policies.Item(key = "DefaultBrowserSettingEnabled", string = "false")})
    public void testDefaultBrowserSettingDisabledByPolicy() {
        startSettings();
        Assert.assertNull(
                "Default Browser preference should not exist when disabled by policy",
                mMainSettings.findPreference(MainSettings.PREF_DEFAULT_BROWSER));

        updateSearchIndex();
        verify(mSearchIndexDataMock)
                .removeEntry(
                        MainSettings.SEARCH_INDEX_DATA_PROVIDER.getUniqueId(
                                MainSettings.PREF_DEFAULT_BROWSER));
    }

    @Test
    @SmallTest
    @Policies.Add({@Policies.Item(key = "DefaultBrowserSettingEnabled", string = "true")})
    public void testDefaultBrowserSettingEnabledByPolicy() {
        startSettings();
        Preference preference = mMainSettings.findPreference(MainSettings.PREF_DEFAULT_BROWSER);
        Assert.assertNotNull(
                "Default Browser preference should exist when enabled by policy", preference);
        Assert.assertTrue("Default Browser preference should be visible", preference.isVisible());

        updateSearchIndex();
        verify(mSearchIndexDataMock, never())
                .removeEntry(
                        MainSettings.SEARCH_INDEX_DATA_PROVIDER.getUniqueId(
                                MainSettings.PREF_DEFAULT_BROWSER));
    }

    @Test
    @SmallTest
    public void testAutofillAndPasswordsEnabledSettingsEntries() {
        startSettings();

        Assert.assertNotNull(
                "Autofill and passwords preference should be visible",
                mMainSettings.findPreference(MainSettings.PREF_AUTOFILL_AND_PASSWORDS));
        Assert.assertEquals(
                mMainSettings.getString(R.string.autofill_and_passwords_settings_title),
                mMainSettings
                        .findPreference(MainSettings.PREF_AUTOFILL_AND_PASSWORDS)
                        .getTitle()
                        .toString());
    }

    @Test
    @SmallTest
    public void testClickAutofillAndPasswordsLaunchesNewScreen() {
        var histogramWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Autofill.YourSavedInfoSettingsPage.VisitReferrer",
                        AutofillSettingsReferrer.SETTINGS_MENU);
        startSettings();

        // Anonymous class as fake is used instead of a mock.
        // ProGuard/R8 sees MainSettings.Observer having single implementation, inlining the
        // implementation instead of the interface and causing a ClassCastException using a mock.
        AtomicBoolean selected = new AtomicBoolean(false);
        MainSettings.Observer observer = preference -> selected.set(true);
        mMainSettings.addObserver(observer);

        onView(allOf(withId(R.id.recycler_view), isDescendantOfA(withId(R.id.preferences_header))))
                .perform(
                        scrollTo(
                                hasDescendant(
                                        withText(R.string.autofill_and_passwords_settings_title))));
        onView(
                        allOf(
                                withText(R.string.autofill_and_passwords_settings_title),
                                isDescendantOfA(withId(R.id.preferences_header))))
                .perform(click());

        onView(
                        allOf(
                                withText(R.string.autofill_and_passwords_settings_title),
                                anyOf(
                                        withParent(withId(R.id.action_bar)),
                                        isDescendantOfA(
                                                withId(R.id.settings_title_in_detailed_pane))),
                                isDisplayed()))
                .check(matches(isDisplayed()));
        assertTrue(selected.get());
        histogramWatcher.assertExpected();
    }

    @Test
    @SmallTest
    public void testOnStartupPreference_newLabel() {
        DeviceInfo.setIsDesktopForTesting(true);
        when(mTestTracker.isInitialized()).thenReturn(true);

        // Simulate the Feature Engagement Tracker declining to trigger the "New" label.
        when(mTestTracker.shouldTriggerHelpUi(
                        eq(FeatureConstants.ON_STARTUP_SETTINGS_NEW_LABEL),
                        any(FeatureProperties.class)))
                .thenReturn(false);
        startSettings();

        // Verify that the preference renders without the "New" label and does not call dismissed.
        Preference onStartupPref =
                assertSettingsExists(MainSettings.PREF_ON_STARTUP, OnStartupSettingsFragment.class);
        String titleWithoutNewLabel = mMainSettings.getString(R.string.on_startup_title);
        assertEquals(titleWithoutNewLabel, onStartupPref.getTitle().toString());
        verify(mTestTracker, never()).dismissed(FeatureConstants.ON_STARTUP_SETTINGS_NEW_LABEL);

        // Simulate the Feature Engagement Tracker triggering the inline promo "New" label on the
        // initial visit and declining on the next resume cycle once the impression cap is reached.
        mSettingsTestRule.finishActivity();
        clearInvocations(mTestTracker);
        when(mTestTracker.isInitialized()).thenReturn(true);
        when(mTestTracker.shouldTriggerHelpUi(
                        eq(FeatureConstants.ON_STARTUP_SETTINGS_NEW_LABEL),
                        argThat(props -> props.getFormat() == UiFormat.INLINE_PROMO)))
                .thenReturn(true, false);
        startSettings();

        // Verify that the "New" badge is appended, dismissed() is called immediately, and FET
        // evaluation happens only once while the fragment stays started.
        String titleWithNewLabel =
                NewLabelUtils.withBadge(
                                mMainSettings.getContext(),
                                mMainSettings.getString(
                                        R.string.prefs_new_label, titleWithoutNewLabel))
                        .toString();
        Preference clickablePref = mMainSettings.findPreference(MainSettings.PREF_ON_STARTUP);
        assertEquals(titleWithNewLabel, clickablePref.getTitle().toString());
        verify(mTestTracker).dismissed(FeatureConstants.ON_STARTUP_SETTINGS_NEW_LABEL);
        verify(mTestTracker, times(1))
                .shouldTriggerHelpUi(eq(FeatureConstants.ON_STARTUP_SETTINGS_NEW_LABEL), any());
        verify(mTestTracker, never()).notifyEvent(EventConstants.SETTINGS_ON_STARTUP_OPENED);

        // Simulate a minimize/resume cycle (onStop -> onStart) and verify FET is re-queried and
        // clears the "New" badge once it stops triggering.
        stopAndResumeMainSettings();
        verify(mTestTracker, times(2))
                .shouldTriggerHelpUi(eq(FeatureConstants.ON_STARTUP_SETTINGS_NEW_LABEL), any());
        assertEquals(titleWithoutNewLabel, clickablePref.getTitle().toString());

        // Re-enable FET triggering across a resume cycle, then navigate to
        // OnStartupSettingsFragment in the detail pane (as Settings Search does) and verify the
        // badge clears immediately.
        when(mTestTracker.shouldTriggerHelpUi(
                        eq(FeatureConstants.ON_STARTUP_SETTINGS_NEW_LABEL),
                        argThat(props -> props.getFormat() == UiFormat.INLINE_PROMO)))
                .thenReturn(true);
        stopAndResumeMainSettings();
        assertEquals(titleWithNewLabel, clickablePref.getTitle().toString());
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    FragmentManager fm = mMainSettings.getParentFragmentManager();
                    fm.beginTransaction()
                            .replace(R.id.preferences_detail, new OnStartupSettingsFragment())
                            .addToBackStack(MainSettings.RESULT_BACKSTACK)
                            .commit();
                    fm.executePendingTransactions();
                });
        verify(mTestTracker).notifyEvent(EventConstants.SETTINGS_ON_STARTUP_OPENED);
        assertEquals(titleWithoutNewLabel, clickablePref.getTitle().toString());

        // Pop the detail fragment, resume with the badge active, click the preference row directly,
        // and verify the used event fires once via OnStartupSettingsFragment#onStart and the badge
        // clears in-place.
        clearInvocations(mTestTracker);
        when(mTestTracker.isInitialized()).thenReturn(true);
        when(mTestTracker.shouldTriggerHelpUi(
                        eq(FeatureConstants.ON_STARTUP_SETTINGS_NEW_LABEL),
                        argThat(props -> props.getFormat() == UiFormat.INLINE_PROMO)))
                .thenReturn(true);
        ThreadUtils.runOnUiThreadBlocking(
                () -> mMainSettings.getParentFragmentManager().popBackStackImmediate());
        stopAndResumeMainSettings();
        assertEquals(titleWithNewLabel, clickablePref.getTitle().toString());
        ThreadUtils.runOnUiThreadBlocking(clickablePref::performClick);
        verify(mTestTracker).notifyEvent(EventConstants.SETTINGS_ON_STARTUP_OPENED);
        assertEquals(titleWithoutNewLabel, clickablePref.getTitle().toString());
    }

    /** Runs the main settings search index update for dynamic rows on mSearchIndexDataMock. */
    private void updateSearchIndex() {
        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        MainSettings.SEARCH_INDEX_DATA_PROVIDER.updateDynamicPreferences(
                                mSettingsTestRule.getActivity(),
                                mSearchIndexDataMock,
                                mMainSettings.getProfile()));
    }

    private void startSettings() {
        mSettingsTestRule.startSettingsActivity();
        mMainSettings = mSettingsTestRule.getFragment();
        Assert.assertNotNull("SettingsActivity failed to launch.", mMainSettings);
    }

    private void verifySigninRowUpdatesOnAccountRemoval() {
        ThreadUtils.runOnUiThreadBlocking(
                () -> SyncServiceFactory.setInstanceForTesting(new FakeSyncServiceImpl()));
        mSyncTestRule.getSigninTestRule().addAccountThenSignin(TestAccounts.ACCOUNT1);
        startSettings();

        SignInPreference signInPreference = mMainSettings.findPreference(MainSettings.PREF_SIGN_IN);
        CriteriaHelper.pollUiThread(
                () -> {
                    Criteria.checkThat(
                            signInPreference.getTitle().toString(),
                            Matchers.is(TestAccounts.ACCOUNT1.getFullName()));
                    Criteria.checkThat(
                            signInPreference.getSummary().toString(),
                            Matchers.is(TestAccounts.ACCOUNT1.getEmail()));
                    Criteria.checkThat(
                            signInPreference.getFragment(),
                            Matchers.is(ManageSyncSettings.class.getName()));
                });

        mSyncTestRule.getSigninTestRule().removeAccount(TestAccounts.ACCOUNT1.getId());

        CriteriaHelper.pollUiThread(
                () -> {
                    Criteria.checkThat(
                            signInPreference.getTitle().toString(),
                            Matchers.is(mMainSettings.getString(R.string.signin_settings_title)));
                    Criteria.checkThat(
                            signInPreference.getSummary().toString(),
                            Matchers.is(
                                    mMainSettings.getString(R.string.signin_settings_subtitle)));
                    Criteria.checkThat(signInPreference.getFragment(), Matchers.nullValue());
                });
    }

    /** Makes the primary account eligible for the AI tier ring. */
    private void setEligibleAiSubscriptionTier() {
        when(mSubscriptionEligibilityService.getAiSubscriptionTier()).thenReturn(1);
        SubscriptionEligibilityServiceFactory.setForTesting(mSubscriptionEligibilityService);
    }

    /** Returns whether the image shown by the account row has the AI tier ring. */
    private boolean signinRowHasAiTierRing(CoreAccountInfo accountInfo) {
        SignInPreference signInPreference = mMainSettings.findPreference(MainSettings.PREF_SIGN_IN);
        return ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    DisplayableProfileData profileData =
                            signInPreference.getProfileDataCache().getById(accountInfo.getId());
                    // The row shows the image of the cached profile data.
                    Assert.assertSame(profileData.getImage(), signInPreference.getIcon());
                    return profileData.hasAiTierRing();
                });
    }

    /** Waits for the account row's cache to have the account's profile data. */
    private void waitForProfileData(CoreAccountInfo accountInfo) {
        SignInPreference signInPreference = mMainSettings.findPreference(MainSettings.PREF_SIGN_IN);
        CriteriaHelper.pollUiThread(
                () ->
                        signInPreference
                                .getProfileDataCache()
                                .hasProfileDataForTesting(accountInfo.getId()));
    }

    /** Renders the account row of Main Settings. */
    private void renderSigninRow(String goldenName) throws IOException {
        onView(allOf(withId(R.id.recycler_view), isDescendantOfA(withId(R.id.preferences_header))))
                .perform(scrollTo(withId(R.id.account_management_account_row)));
        onView(withId(R.id.account_management_account_row)).check(matches(isDisplayed()));

        View accountRow =
                mSettingsTestRule.getActivity().findViewById(R.id.account_management_account_row);
        ChromeRenderTestRule.sanitize(accountRow);
        mRenderTestRule.render(accountRow, goldenName);
    }

    private void configureMockSearchEngine() {
        TemplateUrlServiceFactory.setInstanceForTesting(mMockTemplateUrlService);
        Mockito.doReturn(mMockSearchEngine)
                .when(mMockTemplateUrlService)
                .getDefaultSearchEngineTemplateUrl();

        Mockito.doReturn(SEARCH_ENGINE_SHORT_NAME).when(mMockSearchEngine).getShortName();
    }

    private void waitForOptionsMenu() {
        // SettingsInTab doesn't have an options / help menu.
        if (SettingsInTab.shouldOpenSettingsInTab()) return;

        CriteriaHelper.pollUiThread(
                () -> {
                    return mSettingsTestRule.getActivity().findViewById(R.id.menu_id_general_help)
                            != null;
                });
    }

    /**
     * Assert the target preference exists in the main settings and creates the expected fragment,
     * then return that preference.
     *
     * @param prefKey preference key for {@link
     *     androidx.preference.PreferenceFragmentCompat#findPreference(CharSequence)}
     * @param settingsFragmentClass class name that the target preference is holding
     * @return the target preference if exists, raise {@link AssertionError} otherwise.
     */
    private Preference assertSettingsExists(String prefKey, @Nullable Class settingsFragmentClass) {
        Preference pref = mMainSettings.findPreference(prefKey);
        Assert.assertNotNull("Preference is missing: " + prefKey, pref);

        if (settingsFragmentClass == null) return pref;

        String fragment = ThreadUtils.runOnUiThreadBlocking(pref::getFragment);
        try {
            Assert.assertNotNull("Fragment attached to the preference is null.", fragment);
            Assert.assertEquals(
                    "Preference class is different.",
                    settingsFragmentClass,
                    Class.forName(fragment));
        } catch (ClassNotFoundException e) {
            throw new AssertionError("Pref fragment <" + fragment + "> is not found.");
        }
        return pref;
    }

    private boolean supportNotificationSettings() {
        return PackageManagerUtils.canResolveActivity(
                new Intent(Settings.ACTION_APP_NOTIFICATION_SETTINGS));
    }

    private void stopAndResumeMainSettings() {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    FragmentManager fm = mMainSettings.getParentFragmentManager();
                    fm.beginTransaction()
                            .setMaxLifecycle(mMainSettings, Lifecycle.State.CREATED)
                            .commitNow();
                    fm.beginTransaction()
                            .setMaxLifecycle(mMainSettings, Lifecycle.State.RESUMED)
                            .commitNow();
                });
    }
}
