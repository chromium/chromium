// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.toolbar.signin_button;

import static androidx.test.espresso.matcher.ViewMatchers.withId;

import static org.chromium.base.test.transit.ViewFinder.waitForView;

import androidx.test.filters.MediumTest;

import org.junit.After;
import org.junit.AfterClass;
import org.junit.Rule;
import org.junit.Test;
import org.junit.rules.ExternalResource;
import org.junit.runner.RunWith;

import org.chromium.base.ThreadUtils;
import org.chromium.base.test.params.ParameterAnnotations.UseMethodParameter;
import org.chromium.base.test.params.ParameterAnnotations.UseMethodParameterBefore;
import org.chromium.base.test.params.ParameterAnnotations.UseRunnerDelegate;
import org.chromium.base.test.params.ParameterizedRunner;
import org.chromium.base.test.util.Batch;
import org.chromium.base.test.util.Feature;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.preferences.Pref;
import org.chromium.chrome.browser.sync.FakeSyncServiceImpl;
import org.chromium.chrome.browser.sync.SyncServiceFactory;
import org.chromium.chrome.test.ChromeJUnit4RunnerDelegate;
import org.chromium.chrome.test.transit.AutoResetCtaTransitTestRule;
import org.chromium.chrome.test.transit.ChromeTransitTestRules;
import org.chromium.chrome.test.util.ChromeRenderTestRule;
import org.chromium.chrome.test.util.browser.signin.SigninTestRule;
import org.chromium.components.signin.SigninFeatures;
import org.chromium.components.signin.test.util.TestAccounts;
import org.chromium.components.user_prefs.UserPrefs;
import org.chromium.content_public.browser.test.NativeLibraryTestUtils;
import org.chromium.ui.test.util.NightModeTestUtils.NightModeParams;

import java.io.IOException;

/** Render tests for {@link SigninButtonCoordinator}. */
@RunWith(ParameterizedRunner.class)
@UseRunnerDelegate(ChromeJUnit4RunnerDelegate.class)
@Batch(Batch.PER_CLASS)
public class SigninButtonRenderTest {
    private static FakeSyncServiceImpl sFakeSyncServiceImpl;

    // Mock sign-in environment needs to be set up before ChromeTabbedActivity launches.
    @Rule(order = 0)
    public final SigninTestRule mSigninTestRule = SigninTestRule.createWithCleanups();

    // Install a shared FakeSyncServiceImpl before ChromeTabbedActivity launches so
    // SigninButtonMediator binds to it for the whole batch (including across night-mode
    // relaunches).
    @Rule(order = 1)
    public final ExternalResource mFakeSyncServiceRule =
            new ExternalResource() {
                @Override
                protected void before() {
                    if (sFakeSyncServiceImpl == null) {
                        NativeLibraryTestUtils.loadNativeLibraryAndInitBrowserProcess();
                        sFakeSyncServiceImpl =
                                ThreadUtils.runOnUiThreadBlocking(FakeSyncServiceImpl::new);
                    }
                    SyncServiceFactory.setInstanceForTesting(sFakeSyncServiceImpl);
                }

                @Override
                protected void after() {
                    sFakeSyncServiceImpl.setRequiresClientUpgrade(false);
                }
            };

    @Rule(order = 2)
    public final AutoResetCtaTransitTestRule mActivityTestRule =
            ChromeTransitTestRules.fastAutoResetCtaActivityRule();

    @Rule
    public final ChromeRenderTestRule mRenderTestRule =
            ChromeRenderTestRule.Builder.withPublicCorpus()
                    .setRevision(2)
                    .setBugComponent(ChromeRenderTestRule.Component.SERVICES_SIGN_IN)
                    .build();

    @UseMethodParameterBefore(NightModeParams.class)
    public void setupNightMode(boolean nightModeEnabled) {
        mActivityTestRule.setNightModeEnabled(nightModeEnabled);
        mRenderTestRule.setNightModeEnabled(nightModeEnabled);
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
                                .clearPref("sync.ai_subscription_tier");
                        setSigninAllowed(true);
                    }
                });
    }

    @AfterClass
    public static void tearDownClass() {
        sFakeSyncServiceImpl = null;
    }

    @Test
    @MediumTest
    @Feature("RenderTest")
    @DisableFeatures(SigninFeatures.ENABLE_AI_SUBSCRIPTION_AVATAR_RING)
    @UseMethodParameter(NightModeParams.class)
    public void testSigninButton_SignedOut(boolean nightModeEnabled) throws IOException {
        startActivityOnNtp();

        waitForView(withId(R.id.signin_button));

        mRenderTestRule.render(
                mActivityTestRule.getActivity().findViewById(R.id.signin_button),
                "signin_button_signed_out");
    }

    @Test
    @MediumTest
    @Feature("RenderTest")
    @EnableFeatures(SigninFeatures.ENABLE_AI_SUBSCRIPTION_AVATAR_RING)
    @UseMethodParameter(NightModeParams.class)
    public void testSigninButton_SignedOut_aiTierRingEnabled(boolean nightModeEnabled)
            throws IOException {
        startActivityOnNtp();

        waitForView(withId(R.id.signin_button));

        mRenderTestRule.render(
                mActivityTestRule.getActivity().findViewById(R.id.signin_button),
                "signin_button_signed_out_ai_tier_ring_enabled");
    }

    @Test
    @MediumTest
    @Feature("RenderTest")
    @DisableFeatures(SigninFeatures.ENABLE_AI_SUBSCRIPTION_AVATAR_RING)
    @UseMethodParameter(NightModeParams.class)
    public void testSigninButton_SignedOut_SigninDisabled(boolean nightModeEnabled)
            throws IOException {
        startActivityOnNtp();

        setSigninAllowed(false);

        waitForView(withId(R.id.signin_button));

        mRenderTestRule.render(
                mActivityTestRule.getActivity().findViewById(R.id.signin_button),
                "signin_button_signed_out_signin_disabled");
    }

    @Test
    @MediumTest
    @Feature("RenderTest")
    @DisableFeatures(SigninFeatures.ENABLE_AI_SUBSCRIPTION_AVATAR_RING)
    @UseMethodParameter(NightModeParams.class)
    public void testSigninButton_SignedIn_Avatar(boolean nightModeEnabled) throws IOException {
        startActivityOnNtp();

        mSigninTestRule.addAccountThenSignin(TestAccounts.ACCOUNT1);

        waitForView(withId(R.id.signin_button));

        mRenderTestRule.render(
                mActivityTestRule.getActivity().findViewById(R.id.signin_button),
                "signin_button_signed_in_avatar");
    }

    @Test
    @MediumTest
    @Feature("RenderTest")
    @DisableFeatures(SigninFeatures.ENABLE_AI_SUBSCRIPTION_AVATAR_RING)
    @UseMethodParameter(NightModeParams.class)
    public void testSigninButtonWithErrorBadge(boolean nightModeEnabled) throws IOException {
        startActivityOnNtp();

        mSigninTestRule.addAccountThenSignin(TestAccounts.ACCOUNT1);

        // Test transition to error.
        sFakeSyncServiceImpl.setRequiresClientUpgrade(true);

        waitForView(withId(R.id.signin_button));

        mRenderTestRule.render(
                mActivityTestRule.getActivity().findViewById(R.id.signin_button),
                "signin_button_identity_error_exist");
    }

    @Test
    @MediumTest
    @Feature("RenderTest")
    @EnableFeatures(SigninFeatures.ENABLE_AI_SUBSCRIPTION_AVATAR_RING)
    @UseMethodParameter(NightModeParams.class)
    public void testSigninButton_SignedIn_withAiTierRingEnabled_identityErrorExist(
            boolean nightModeEnabled) throws IOException {
        startActivityOnNtp();

        mSigninTestRule.addAccountThenSignin(TestAccounts.ACCOUNT1);

        // Test transition to error.
        sFakeSyncServiceImpl.setRequiresClientUpgrade(true);

        waitForView(withId(R.id.signin_button));

        // Set the pref natively to trigger the AI tier ring.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    UserPrefs.get(mActivityTestRule.getProfile(/* incognito= */ false))
                            .setInteger("sync.ai_subscription_tier", 1);
                });

        mRenderTestRule.render(
                mActivityTestRule.getActivity().findViewById(R.id.signin_button),
                "signin_button_identity_error_exist_with_ai_tier_ring");
    }

    @Test
    @MediumTest
    @Feature("RenderTest")
    @EnableFeatures(SigninFeatures.ENABLE_AI_SUBSCRIPTION_AVATAR_RING)
    @UseMethodParameter(NightModeParams.class)
    public void testSigninButton_SignedIn_withAiTierRingEnabled(boolean nightModeEnabled)
            throws IOException {
        startActivityOnNtp();

        mSigninTestRule.addAccountThenSignin(TestAccounts.ACCOUNT1);

        waitForView(withId(R.id.signin_button));

        // Set the pref natively to trigger the AI tier ring.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    UserPrefs.get(mActivityTestRule.getProfile(/* incognito= */ false))
                            .setInteger("sync.ai_subscription_tier", 1);
                });

        mRenderTestRule.render(
                mActivityTestRule.getActivity().findViewById(R.id.signin_button),
                "signin_button_signed_in_with_ai_tier_ring");
    }

    private void startActivityOnNtp() {
        mActivityTestRule.startOnNtp();
    }

    private void setSigninAllowed(boolean allowed) {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    UserPrefs.get(mActivityTestRule.getProfile(/* incognito= */ false))
                            .setBoolean(Pref.SIGNIN_ALLOWED, allowed);
                });
    }
}
