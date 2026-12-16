// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.toolbar.signin_button;

import static androidx.test.espresso.matcher.ViewMatchers.withId;
import static androidx.test.espresso.matcher.ViewMatchers.withText;

import static org.hamcrest.Matchers.allOf;
import static org.junit.Assert.assertNotNull;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.when;

import static org.chromium.base.test.transit.ViewFinder.waitForView;

import androidx.test.filters.MediumTest;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;

import org.chromium.base.DeviceInfo;
import org.chromium.base.ServiceLoaderUtil;
import org.chromium.base.ThreadUtils;
import org.chromium.base.test.params.ParameterAnnotations.UseMethodParameter;
import org.chromium.base.test.params.ParameterAnnotations.UseMethodParameterBefore;
import org.chromium.base.test.params.ParameterAnnotations.UseRunnerDelegate;
import org.chromium.base.test.params.ParameterizedRunner;
import org.chromium.base.test.util.Batch;
import org.chromium.base.test.util.CallbackHelper;
import org.chromium.base.test.util.Feature;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.test.util.ImportantFormFactors;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.night_mode.ChromeNightModeTestUtils;
import org.chromium.chrome.browser.preferences.Pref;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileManager;
import org.chromium.chrome.browser.signin.services.SubscriptionTierBrandingDelegate;
import org.chromium.chrome.browser.subscription_eligibility.AiSubscriptionTierNames;
import org.chromium.chrome.browser.subscription_eligibility.AiSubscriptionTierNamesJni;
import org.chromium.chrome.browser.subscription_eligibility.SubscriptionEligibilityService;
import org.chromium.chrome.browser.subscription_eligibility.SubscriptionEligibilityServiceFactory;
import org.chromium.chrome.browser.sync.FakeSyncServiceImpl;
import org.chromium.chrome.browser.sync.SyncServiceFactory;
import org.chromium.chrome.test.ChromeJUnit4RunnerDelegate;
import org.chromium.chrome.test.transit.ChromeTransitTestRules;
import org.chromium.chrome.test.transit.FreshCtaTransitTestRule;
import org.chromium.chrome.test.transit.MultiProfileCleanupRule;
import org.chromium.chrome.test.util.ChromeRenderTestRule;
import org.chromium.chrome.test.util.browser.signin.FakeSubscriptionTierBrandingDelegate;
import org.chromium.chrome.test.util.browser.signin.SigninTestRule;
import org.chromium.components.signin.SigninFeatures;
import org.chromium.components.signin.test.util.TestAccounts;
import org.chromium.components.user_prefs.UserPrefs;
import org.chromium.ui.base.DeviceFormFactor;
import org.chromium.ui.test.util.NightModeTestUtils.NightModeParams;

import java.io.IOException;
import java.util.concurrent.TimeoutException;
import java.util.concurrent.atomic.AtomicReference;

/** Render tests for the Account Menu popup on desktop Android. */
@RunWith(ParameterizedRunner.class)
@UseRunnerDelegate(ChromeJUnit4RunnerDelegate.class)
@Batch(Batch.PER_CLASS)
@ImportantFormFactors(DeviceFormFactor.DESKTOP)
@EnableFeatures({
    SigninFeatures.SIGNIN_BUTTON_PROFILE_MENU,
    SigninFeatures.SIGNIN_BUTTON_PROFILE_MENU_REFINEMENTS,
    SigninFeatures.ENABLE_AI_SUBSCRIPTION_AVATAR_RING,
    SigninFeatures.AI_SUBSCRIPTION_AVATAR_RING_FOLLOWUP,
})
@DisableFeatures(ChromeFeatureList.ANDROID_MULTIPROFILE)
public class AccountMenuRenderTest {
    private static final String TIER_NAME = "Tier name";

    // Mock sign-in environment needs to be destroyed after ChromeTabbedActivity in case there are
    // observers registered in the AccountManagerFacade mock.
    @Rule(order = 0)
    public final SigninTestRule mSigninTestRule = SigninTestRule.createWithCleanups();

    @Rule(order = 1)
    public final FreshCtaTransitTestRule mActivityTestRule =
            ChromeTransitTestRules.freshChromeTabbedActivityRule();

    @Rule(order = 2)
    public final MultiProfileCleanupRule mMultiProfileCleanupRule = new MultiProfileCleanupRule();

    @Rule(order = 3)
    public final ChromeRenderTestRule mRenderTestRule =
            ChromeRenderTestRule.Builder.withPublicCorpus()
                    .setBugComponent(ChromeRenderTestRule.Component.SERVICES_SIGN_IN)
                    .build();

    @UseMethodParameterBefore(NightModeParams.class)
    public void setupNightMode(boolean nightModeEnabled) {
        ChromeNightModeTestUtils.setUpNightModeForChromeActivity(nightModeEnabled);
        mRenderTestRule.setNightModeEnabled(nightModeEnabled);
    }

    @Before
    public void setUp() {
        DeviceInfo.setIsDesktopForTesting(true);
        mActivityTestRule.startOnNtp();
    }

    @After
    public void tearDown() {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    var activity = mActivityTestRule.getActivity();
                    if (activity != null
                            && !activity.isDestroyed()
                            && activity.getProfileProviderSupplier().get() != null) {
                        UserPrefs.get(mActivityTestRule.getProfile(/* incognito= */ false))
                                .clearPref(Pref.SIGNIN_ALLOWED);
                    }
                });
        DeviceInfo.resetIsDesktopForTesting();
    }

    @Test
    @MediumTest
    @Feature("RenderTest")
    @UseMethodParameter(NightModeParams.class)
    public void testAccountMenu_SignedOut(boolean nightModeEnabled) throws IOException {
        openAccountMenu();
        waitForView(withId(R.id.account_menu_signin_button));

        renderAccountMenu("account_menu_signed_out");
    }

    @Test
    @MediumTest
    @Feature("RenderTest")
    @UseMethodParameter(NightModeParams.class)
    public void testAccountMenu_SignedOut_SigninDisabled(boolean nightModeEnabled)
            throws IOException {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    UserPrefs.get(mActivityTestRule.getProfile(/* incognito= */ false))
                            .setBoolean(Pref.SIGNIN_ALLOWED, false);
                });

        openAccountMenu();
        waitForView(withText(R.string.menu_passwords_and_autofill));

        renderAccountMenu("account_menu_signed_out_signin_disabled");
    }

    @Test
    @MediumTest
    @Feature("RenderTest")
    @UseMethodParameter(NightModeParams.class)
    public void testAccountMenu_SignedIn(boolean nightModeEnabled) throws IOException {
        mSigninTestRule.addAccountThenSignin(TestAccounts.ACCOUNT1);

        openAccountMenu();
        // Wait for the identity card to be populated with the signed-in account's profile data.
        waitForView(
                allOf(
                        withId(R.id.account_menu_identity_name),
                        withText(TestAccounts.ACCOUNT1.getFullName())));
        waitForView(
                allOf(
                        withId(R.id.account_menu_identity_email),
                        withText(TestAccounts.ACCOUNT1.getEmail())));

        renderAccountMenu("account_menu_signed_in");
    }

    @Test
    @MediumTest
    @Feature("RenderTest")
    @UseMethodParameter(NightModeParams.class)
    public void testAccountMenu_SignedIn_AiTierRing(boolean nightModeEnabled) throws IOException {
        SubscriptionEligibilityService subscriptionEligibilityService =
                mock(SubscriptionEligibilityService.class);
        when(subscriptionEligibilityService.getAiSubscriptionTier()).thenReturn(1);
        SubscriptionEligibilityServiceFactory.setForTesting(subscriptionEligibilityService);
        // Placeholder names and branding, so that the images don't depend on the build's.
        AiSubscriptionTierNames.Natives tierNamesJni = mock(AiSubscriptionTierNames.Natives.class);
        when(tierNamesJni.getShortName(anyInt())).thenReturn(TIER_NAME);
        when(tierNamesJni.getFullName(anyInt())).thenReturn("Full tier name");
        when(tierNamesJni.shouldShowDecoration(anyInt())).thenReturn(true);
        AiSubscriptionTierNamesJni.setInstanceForTesting(tierNamesJni);
        ServiceLoaderUtil.setInstanceForTesting(
                SubscriptionTierBrandingDelegate.class, new FakeSubscriptionTierBrandingDelegate());
        // A sync service without errors, since identity errors hide the ring. On devices with an
        // older GMS Core, the real one reports NEEDS_UPM_BACKEND_UPGRADE.
        ThreadUtils.runOnUiThreadBlocking(
                () -> SyncServiceFactory.setInstanceForTesting(new FakeSyncServiceImpl()));
        mSigninTestRule.addAccountThenSignin(TestAccounts.ACCOUNT1);

        openAccountMenu();
        waitForView(
                allOf(
                        withId(R.id.account_menu_identity_name),
                        withText(TestAccounts.ACCOUNT1.getFullName())));
        waitForView(allOf(withId(R.id.account_menu_identity_ai_tier_pill), withText(TIER_NAME)));

        renderAccountMenu("account_menu_signed_in_ai_tier_ring");
    }

    @Test
    @MediumTest
    @Feature("RenderTest")
    @UseMethodParameter(NightModeParams.class)
    public void testAccountMenu_SignedIn_ManagedAccount(boolean nightModeEnabled)
            throws IOException {
        mSigninTestRule.addAccountThenSignin(TestAccounts.MANAGED_ACCOUNT);

        openAccountMenu();
        waitForView(withId(R.id.account_menu_managed_header));
        waitForView(
                allOf(
                        withId(R.id.account_menu_identity_name),
                        withText(TestAccounts.MANAGED_ACCOUNT.getFullName())));

        renderAccountMenu("account_menu_signed_in_managed_account");
    }

    @Test
    @MediumTest
    @Feature("RenderTest")
    @EnableFeatures(SigninFeatures.SIGNIN_BUTTON_PROFILE_MENU_ERROR_CARD)
    @UseMethodParameter(NightModeParams.class)
    public void testAccountMenu_SignedIn_WithErrorCard(boolean nightModeEnabled)
            throws IOException {
        FakeSyncServiceImpl fakeSyncService =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> {
                            FakeSyncServiceImpl syncService = new FakeSyncServiceImpl();
                            SyncServiceFactory.setInstanceForTesting(syncService);
                            return syncService;
                        });
        mSigninTestRule.addAccountThenSignin(TestAccounts.ACCOUNT1);
        fakeSyncService.setRequiresClientUpgrade(true);

        openAccountMenu();
        waitForView(withId(R.id.signin_settings_card));
        waitForView(
                allOf(
                        withId(R.id.account_menu_identity_name),
                        withText(TestAccounts.ACCOUNT1.getFullName())));

        renderAccountMenu("account_menu_signed_in_with_error_card");
    }

    @Test
    @MediumTest
    @Feature("RenderTest")
    @EnableFeatures(ChromeFeatureList.ANDROID_MULTIPROFILE)
    @UseMethodParameter(NightModeParams.class)
    public void testAccountMenu_SignedIn_Multiprofile(boolean nightModeEnabled) throws IOException {
        mSigninTestRule.addAccountThenSignin(TestAccounts.ACCOUNT1);

        openAccountMenu();

        waitForView(withText(R.string.account_menu_add_chrome_profile));
        waitForView(
                allOf(
                        withId(R.id.account_menu_identity_name),
                        withText(TestAccounts.ACCOUNT1.getFullName())));

        renderAccountMenu("account_menu_signed_in_multiprofile");
    }

    @Test
    @MediumTest
    @Feature("RenderTest")
    @EnableFeatures(ChromeFeatureList.ANDROID_MULTIPROFILE)
    @UseMethodParameter(NightModeParams.class)
    public void testAccountMenu_SignedIn_MultipleProfiles(boolean nightModeEnabled)
            throws IOException {
        mSigninTestRule.addAccountThenSignin(TestAccounts.ACCOUNT1);
        createSecondaryProfile(TestAccounts.ACCOUNT2.getGivenName());
        createSecondaryProfile(TestAccounts.MANAGED_ACCOUNT.getGivenName());

        openAccountMenu();

        waitForView(withText(R.string.profile_menu_profiles_list_title));
        waitForView(withText(TestAccounts.MANAGED_ACCOUNT.getGivenName()));
        waitForView(withText(TestAccounts.ACCOUNT2.getGivenName()));
        waitForView(
                allOf(
                        withId(R.id.account_menu_identity_name),
                        withText(TestAccounts.ACCOUNT1.getFullName())));

        renderAccountMenu("account_menu_signed_in_multiple_profiles");
    }

    private static void createSecondaryProfile(String name) {
        CallbackHelper helper = new CallbackHelper();
        AtomicReference<Profile> createdProfile = new AtomicReference<>();
        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        ProfileManager.createMultiProfileAsync(
                                name,
                                profile -> {
                                    createdProfile.set(profile);
                                    helper.notifyCalled();
                                }));
        try {
            helper.waitForOnly();
        } catch (TimeoutException e) {
            throw new AssertionError("Timed out creating profile " + name, e);
        }
        assertNotNull(createdProfile.get());
    }

    private void openAccountMenu() {
        waitForView(withId(R.id.signin_button)).click();
        waitForView(withId(R.id.account_menu_container));
    }

    private void renderAccountMenu(String renderId) throws IOException {
        mRenderTestRule.render(waitForView(withId(R.id.account_menu_container)), renderId);
    }
}
