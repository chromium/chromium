// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.touch_to_fill;

import static org.chromium.chrome.browser.touch_to_fill.TouchToFillPasswordManagerProperties.CredentialProperties.CREDENTIAL;
import static org.chromium.chrome.browser.touch_to_fill.TouchToFillPasswordManagerProperties.CredentialProperties.ON_CLICK_LISTENER;
import static org.chromium.chrome.browser.touch_to_fill.TouchToFillPasswordManagerProperties.CredentialProperties.SHOW_SUBMIT_BUTTON;
import static org.chromium.chrome.browser.touch_to_fill.TouchToFillPasswordManagerProperties.FooterProperties.MANAGE_BUTTON_TEXT;
import static org.chromium.chrome.browser.touch_to_fill.TouchToFillPasswordManagerProperties.HeaderProperties.IMAGE_DRAWABLE_ID;
import static org.chromium.chrome.browser.touch_to_fill.TouchToFillPasswordManagerProperties.HeaderProperties.SUBTITLE;
import static org.chromium.chrome.browser.touch_to_fill.TouchToFillPasswordManagerProperties.HeaderProperties.TITLE;
import static org.chromium.chrome.browser.touch_to_fill.TouchToFillPasswordManagerProperties.SHEET_ITEMS;
import static org.chromium.chrome.browser.touch_to_fill.TouchToFillPasswordManagerProperties.VISIBLE;
import static org.chromium.chrome.browser.touch_to_fill.TouchToFillPasswordManagerProperties.WebAuthnCredentialProperties.SHOW_WEBAUTHN_SUBMIT_BUTTON;
import static org.chromium.chrome.browser.touch_to_fill.TouchToFillPasswordManagerProperties.WebAuthnCredentialProperties.WEBAUTHN_CREDENTIAL;
import static org.chromium.ui.base.LocalizationUtils.setRtlForTesting;

import static java.util.Arrays.asList;

import android.content.res.Configuration;
import android.view.View;

import androidx.test.filters.MediumTest;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;

import org.chromium.base.Callback;
import org.chromium.base.ThreadUtils;
import org.chromium.base.test.params.ParameterAnnotations;
import org.chromium.base.test.params.ParameterSet;
import org.chromium.base.test.params.ParameterizedRunner;
import org.chromium.base.test.transit.Triggers;
import org.chromium.base.test.util.DoNotBatch;
import org.chromium.base.test.util.Feature;
import org.chromium.chrome.browser.night_mode.ChromeNightModeTestUtils;
import org.chromium.chrome.browser.password_manager.GetLoginMatchType;
import org.chromium.chrome.browser.password_manager.PasswordManagerResourceProvider;
import org.chromium.chrome.browser.password_manager.PasswordManagerResourceProviderFactory;
import org.chromium.chrome.browser.touch_to_fill.TouchToFillPasswordManagerProperties.CredentialProperties;
import org.chromium.chrome.browser.touch_to_fill.TouchToFillPasswordManagerProperties.FooterProperties;
import org.chromium.chrome.browser.touch_to_fill.TouchToFillPasswordManagerProperties.HeaderProperties;
import org.chromium.chrome.browser.touch_to_fill.data.Credential;
import org.chromium.chrome.browser.touch_to_fill.data.WebauthnCredential;
import org.chromium.chrome.test.ChromeJUnit4RunnerDelegate;
import org.chromium.chrome.test.transit.ChromeTransitTestRules;
import org.chromium.chrome.test.transit.FreshCtaTransitTestRule;
import org.chromium.chrome.test.transit.page.WebPageStation;
import org.chromium.chrome.test.transit.ui.BottomSheetFacility;
import org.chromium.chrome.test.transit.ui.BottomSheetStateCondition;
import org.chromium.chrome.test.util.ChromeRenderTestRule;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController;
import org.chromium.ui.modelutil.MVCListAdapter;
import org.chromium.ui.modelutil.PropertyModel;
import org.chromium.ui.test.util.RenderTestRule.Component;
import org.chromium.url.GURL;
import org.chromium.url.JUnitTestGURLs;

import java.util.Arrays;
import java.util.List;
import java.util.Locale;

/** These tests render screenshots of touch to fill sheet and compare them to a gold standard. */
@RunWith(ParameterizedRunner.class)
@ParameterAnnotations.UseRunnerDelegate(ChromeJUnit4RunnerDelegate.class)
@DoNotBatch(reason = "The tests can't be batched because they run for different set-ups.")
public class TouchToFillPasswordManagerRenderTest {
    @ParameterAnnotations.ClassParameter
    private static final List<ParameterSet> sClassParams =
            Arrays.asList(
                    new ParameterSet().value(false, false).name("Default"),
                    new ParameterSet().value(false, true).name("RTL"),
                    new ParameterSet().value(true, false).name("NightMode"));

    private static final GURL TEST_URL = JUnitTestGURLs.EXAMPLE_URL;
    private static final Credential ARON =
            new Credential.Builder()
                    .setUsername("אהרן")
                    .setPassword("S3cr3t")
                    .setFormattedUsername("אהרן")
                    .setOriginUrl("")
                    .setDisplayName("example.com")
                    .setMatchType(GetLoginMatchType.EXACT)
                    .setLastUsedMsSinceEpoch(0)
                    .build();
    private static final Credential BOB =
            new Credential.Builder()
                    .setUsername("Bob")
                    .setPassword("*****")
                    .setFormattedUsername("Bob")
                    .setOriginUrl("")
                    .setDisplayName("example.com")
                    .setMatchType(GetLoginMatchType.EXACT)
                    .setLastUsedMsSinceEpoch(0)
                    .build();
    private static final Credential MARIAM =
            new Credential.Builder()
                    .setUsername("مريم")
                    .setPassword("***")
                    .setFormattedUsername("مريم")
                    .setOriginUrl("")
                    .setDisplayName("example.com")
                    .setMatchType(GetLoginMatchType.EXACT)
                    .setLastUsedMsSinceEpoch(0)
                    .build();
    private static final byte[] RANDOM_ID = new byte[] {0};
    private static final WebauthnCredential BATMAN =
            new WebauthnCredential("example.com", RANDOM_ID, RANDOM_ID, "batman");
    private static final WebauthnCredential PETROL =
            new WebauthnCredential("example.com", RANDOM_ID, RANDOM_ID, "petrol");
    private static final WebauthnCredential SPOR =
            new WebauthnCredential("example.com", RANDOM_ID, RANDOM_ID, "spor");

    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private Callback<Integer> mDismissHandler;
    @Mock private Callback<Credential> mCredentialCallback;

    private final boolean mUseRtlLayout;
    private PropertyModel mModel;
    private TouchToFillPasswordManagerView mTouchToFillView;
    private BottomSheetController mBottomSheetController;
    PasswordManagerResourceProvider mResourceProvider;
    private WebPageStation mPage;
    private BottomSheetFacility<WebPageStation> mBottomSheet;

    @Rule
    public FreshCtaTransitTestRule mActivityTestRule =
            ChromeTransitTestRules.freshChromeTabbedActivityRule();

    @Rule
    public final ChromeRenderTestRule mRenderTestRule =
            ChromeRenderTestRule.Builder.withPublicCorpus()
                    .setRevision(9)
                    .setBugComponent(Component.UI_BROWSER_AUTOFILL)
                    .build();

    public TouchToFillPasswordManagerRenderTest(boolean nightModeEnabled, boolean useRtlLayout) {
        mUseRtlLayout = useRtlLayout;
        setRtlForTesting(useRtlLayout);
        ChromeNightModeTestUtils.setUpNightModeForChromeActivity(nightModeEnabled);
        mRenderTestRule.setNightModeEnabled(nightModeEnabled);
        mRenderTestRule.setVariantPrefix(useRtlLayout ? "RTL" : "LTR");
    }

    @Before
    public void setUp() throws InterruptedException {
        mPage = mActivityTestRule.startOnBlankPage();
        mActivityTestRule.waitForActivityCompletelyLoaded();
        if (mUseRtlLayout) {
            ThreadUtils.runOnUiThreadBlocking(
                    () -> {
                        var activity = mPage.getActivity();
                        Configuration config =
                                new Configuration(activity.getResources().getConfiguration());
                        config.setLayoutDirection(Locale.forLanguageTag("ar"));
                        activity.getResources()
                                .updateConfiguration(
                                        config, activity.getResources().getDisplayMetrics());
                        activity.getWindow()
                                .getDecorView()
                                .setLayoutDirection(View.LAYOUT_DIRECTION_RTL);
                    });
        }
        mBottomSheetController =
                mActivityTestRule
                        .getActivity()
                        .getRootUiCoordinatorForTesting()
                        .getBottomSheetController();
        mResourceProvider = PasswordManagerResourceProviderFactory.create();
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mModel =
                            TouchToFillPasswordManagerProperties.createDefaultModel(
                                    mDismissHandler);
                    mTouchToFillView =
                            new TouchToFillPasswordManagerView(
                                    mActivityTestRule.getActivity(), mBottomSheetController);
                    mTouchToFillView.applyRtlLayoutForTesting();
                    TouchToFillPasswordManagerCoordinator.setUpModelChangeProcessors(
                            mModel, mTouchToFillView);
                });
    }

    @After
    public void tearDown() {
        setRtlForTesting(false);
        // Hide the bottom sheet before tearing down the activity. Otherwise pending
        // main-thread runnables posted by ViewRootImpl (e.g. fit-system-windows) keep
        // strong references to the bottom sheet's view hierarchy and the destroyed
        // ChromeTabbedActivity, causing LeakCanary failures in @AfterClass.
        if (mModel != null) {
            if (mBottomSheet != null) {
                mBottomSheet.runOnUiThreadTo(() -> mModel.set(VISIBLE, false)).exitFacility();
                mBottomSheet = null;
            } else if (mBottomSheetController != null) {
                Triggers.runOnUiThreadTo(() -> mModel.set(VISIBLE, false))
                        .withPossiblyAlreadyFulfilled()
                        .waitFor(
                                BottomSheetStateCondition.forHidden(
                                        mActivityTestRule::getActivity));
            }
        }
        mTouchToFillView = null;
        mModel = null;
        mBottomSheetController = null;
    }

    @Test
    @MediumTest
    @Feature({"RenderTest"})
    public void testShowsOneCredentialModern() throws Exception {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    addHeader(
                            mActivityTestRule
                                    .getActivity()
                                    .getString(R.string.touch_to_fill_sheet_uniform_title));
                    mModel.get(SHEET_ITEMS).addAll(asList(buildCredentialItem(ARON)));
                    addButton(ARON);
                    addFooter();
                });

        BottomSheetFacility<WebPageStation> sheet = showSheet();

        mRenderTestRule.render(
                sheet.bottomSheetViewElement.value(), "ttf_shows_one_credential_modern_ui");
    }

    @Test
    @MediumTest
    @Feature({"RenderTest"})
    public void testShowsOneCredentialModernHalfState() throws Exception {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    addHeader(
                            mActivityTestRule
                                    .getActivity()
                                    .getString(R.string.touch_to_fill_sheet_uniform_title));
                    mModel.get(SHEET_ITEMS).addAll(asList(buildCredentialItem(ARON)));
                    addButton(ARON);
                    addFooter();
                });

        BottomSheetFacility<WebPageStation> sheet = showSheet();

        mRenderTestRule.render(
                sheet.bottomSheetElement.value(), "ttf_shows_one_credential_modern_ui_half_state");
    }

    @Test
    @MediumTest
    @Feature({"RenderTest"})
    public void testShowsTwoCredentialsModern() throws Exception {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    addHeader(
                            mActivityTestRule
                                    .getActivity()
                                    .getString(R.string.touch_to_fill_sheet_uniform_title));
                    mModel.get(SHEET_ITEMS);
                    mModel.get(SHEET_ITEMS)
                            .addAll(asList(buildCredentialItem(ARON), buildCredentialItem(BOB)));
                    addFooter();
                });

        BottomSheetFacility<WebPageStation> sheet = showSheet();

        mRenderTestRule.render(
                sheet.bottomSheetViewElement.value(), "ttf_shows_two_credentials_modern_ui");
    }

    @Test
    @MediumTest
    @Feature({"RenderTest"})
    public void testShowsTwoCredentialsModernHalfState() throws Exception {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    addHeader(
                            mActivityTestRule
                                    .getActivity()
                                    .getString(R.string.touch_to_fill_sheet_uniform_title));
                    mModel.get(SHEET_ITEMS);
                    mModel.get(SHEET_ITEMS)
                            .addAll(asList(buildCredentialItem(ARON), buildCredentialItem(BOB)));
                    addFooter();
                });

        BottomSheetFacility<WebPageStation> sheet = showSheet();

        mRenderTestRule.render(
                sheet.bottomSheetElement.value(), "ttf_shows_two_credentials_modern_ui_half_state");
    }

    @Test
    @MediumTest
    @Feature({"RenderTest"})
    public void testShowsThreeCredentialsModern() throws Exception {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    addHeader(
                            mActivityTestRule
                                    .getActivity()
                                    .getString(R.string.touch_to_fill_sheet_uniform_title));
                    mModel.get(SHEET_ITEMS)
                            .addAll(
                                    asList(
                                            buildCredentialItem(ARON),
                                            buildCredentialItem(BOB),
                                            buildCredentialItem(MARIAM)));
                    addFooter();
                });

        BottomSheetFacility<WebPageStation> sheet = showSheet();

        mRenderTestRule.render(
                sheet.bottomSheetViewElement.value(), "ttf_shows_three_credentials_modern_ui");
    }

    @Test
    @MediumTest
    @Feature({"RenderTest"})
    public void testShowsThreeCredentialsModernHalfState() throws Exception {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    addHeader(
                            mActivityTestRule
                                    .getActivity()
                                    .getString(R.string.touch_to_fill_sheet_uniform_title));
                    mModel.get(SHEET_ITEMS)
                            .addAll(
                                    asList(
                                            buildCredentialItem(ARON),
                                            buildCredentialItem(BOB),
                                            buildCredentialItem(MARIAM)));
                    addFooter();
                });

        BottomSheetFacility<WebPageStation> sheet = showSheet();

        mRenderTestRule.render(
                sheet.bottomSheetElement.value(),
                "ttf_shows_three_credentials_modern_ui_half_state");
    }

    @Test
    @MediumTest
    @Feature({"RenderTest"})
    public void testShowsThreeCredentialsWhenThereAreFiveModernHalfState() throws Exception {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    addHeader(
                            mActivityTestRule
                                    .getActivity()
                                    .getString(R.string.touch_to_fill_sheet_uniform_title));
                    mModel.get(SHEET_ITEMS)
                            .addAll(
                                    asList(
                                            buildWebAuthnCredentialItem(BATMAN),
                                            buildWebAuthnCredentialItem(PETROL),
                                            buildWebAuthnCredentialItem(SPOR),
                                            buildCredentialItem(ARON),
                                            buildCredentialItem(BOB)));
                    addFooter();
                });

        BottomSheetFacility<WebPageStation> sheet = showSheet();

        mRenderTestRule.render(
                sheet.bottomSheetElement.value(),
                "ttf_shows_three_credentials_when_there_are_five_modern_ui_half_state");
    }

    /** Shows the sheet via the model, waits for it to open and keeps it for tearDown(). */
    private BottomSheetFacility<WebPageStation> showSheet() {
        mBottomSheet =
                mPage.runOnUiThreadTo(() -> mModel.set(VISIBLE, true))
                        .enterFacility(new BottomSheetFacility<>());
        return mBottomSheet;
    }

    private MVCListAdapter.ListItem buildCredentialItem(Credential credential) {
        return buildSheetItem(
                TouchToFillPasswordManagerProperties.ItemType.CREDENTIAL,
                credential,
                mCredentialCallback,
                false);
    }

    private MVCListAdapter.ListItem buildWebAuthnCredentialItem(WebauthnCredential credential) {
        return new MVCListAdapter.ListItem(
                TouchToFillPasswordManagerProperties.ItemType.WEBAUTHN_CREDENTIAL,
                new PropertyModel.Builder(
                                TouchToFillPasswordManagerProperties.WebAuthnCredentialProperties
                                        .ALL_KEYS)
                        .with(WEBAUTHN_CREDENTIAL, credential)
                        .with(SHOW_WEBAUTHN_SUBMIT_BUTTON, false)
                        .build());
    }

    private static MVCListAdapter.ListItem buildSheetItem(
            @TouchToFillPasswordManagerProperties.ItemType int itemType,
            Credential credential,
            Callback<Credential> callback,
            boolean showSubmitButton) {
        return new MVCListAdapter.ListItem(
                itemType,
                new PropertyModel.Builder(
                                TouchToFillPasswordManagerProperties.CredentialProperties.ALL_KEYS)
                        .with(CREDENTIAL, credential)
                        .with(ON_CLICK_LISTENER, callback)
                        .with(SHOW_SUBMIT_BUTTON, showSubmitButton)
                        .build());
    }

    private void addHeader(String title) {
        mModel.get(SHEET_ITEMS)
                .add(
                        new MVCListAdapter.ListItem(
                                TouchToFillPasswordManagerProperties.ItemType.HEADER,
                                new PropertyModel.Builder(HeaderProperties.ALL_KEYS)
                                        .with(TITLE, title)
                                        .with(SUBTITLE, TEST_URL.getSpec())
                                        .with(
                                                IMAGE_DRAWABLE_ID,
                                                mResourceProvider.getPasswordManagerIcon())
                                        .build()));
    }

    private void addButton(Credential credential) {
        mModel.get(SHEET_ITEMS)
                .add(
                        new MVCListAdapter.ListItem(
                                TouchToFillPasswordManagerProperties.ItemType.FILL_BUTTON,
                                new PropertyModel.Builder(CredentialProperties.ALL_KEYS)
                                        .with(CREDENTIAL, ARON)
                                        .with(
                                                ON_CLICK_LISTENER,
                                                (Credential clickedCredential) -> {})
                                        .with(SHOW_SUBMIT_BUTTON, true)
                                        .build()));
    }

    private void addFooter() {
        mModel.get(SHEET_ITEMS)
                .add(
                        new MVCListAdapter.ListItem(
                                TouchToFillPasswordManagerProperties.ItemType.FOOTER,
                                new PropertyModel.Builder(FooterProperties.ALL_KEYS)
                                        .with(
                                                MANAGE_BUTTON_TEXT,
                                                mActivityTestRule
                                                        .getActivity()
                                                        .getString(R.string.manage_passwords))
                                        .build()));
    }
}
