// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.touch_to_fill;

import static androidx.test.espresso.assertion.ViewAssertions.matches;
import static androidx.test.espresso.matcher.ViewMatchers.isDisplayed;
import static androidx.test.espresso.matcher.ViewMatchers.withId;
import static androidx.test.espresso.matcher.ViewMatchers.withText;

import static com.google.common.truth.Truth.assertThat;

import static org.mockito.ArgumentMatchers.any;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.timeout;
import static org.mockito.Mockito.verify;

import static org.chromium.base.ThreadUtils.runOnUiThreadBlocking;
import static org.chromium.base.test.transit.ViewFinder.waitForView;
import static org.chromium.base.test.util.CriteriaHelper.pollUiThread;
import static org.chromium.chrome.browser.autofill.AutofillTestHelper.singleMouseClickView;
import static org.chromium.chrome.browser.touch_to_fill.TouchToFillPasswordManagerMediator.POTENTIALLY_UNINTENDED_INPUT_THRESHOLD_MS;
import static org.chromium.ui.test.util.DeviceRestriction.RESTRICTION_TYPE_NON_AUTO;

import android.annotation.SuppressLint;
import android.content.Context;
import android.content.res.Resources;
import android.view.View;
import android.widget.TextView;

import androidx.annotation.NonNull;
import androidx.annotation.Nullable;
import androidx.annotation.StringRes;
import androidx.recyclerview.widget.RecyclerView;
import androidx.test.espresso.Espresso;
import androidx.test.filters.MediumTest;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;

import org.chromium.base.FakeTimeTestRule;
import org.chromium.base.test.util.Batch;
import org.chromium.base.test.util.CriteriaHelper;
import org.chromium.base.test.util.DisableIf;
import org.chromium.base.test.util.DisabledTest;
import org.chromium.base.test.util.Restriction;
import org.chromium.base.test.util.ScalableTimeout;
import org.chromium.chrome.browser.password_manager.GetLoginMatchType;
import org.chromium.chrome.browser.touch_to_fill.common.BottomSheetFocusHelper;
import org.chromium.chrome.browser.touch_to_fill.data.Credential;
import org.chromium.chrome.browser.touch_to_fill.data.WebauthnCredential;
import org.chromium.chrome.test.ChromeJUnit4ClassRunner;
import org.chromium.chrome.test.transit.ChromeTransitTestRules;
import org.chromium.chrome.test.transit.FreshCtaTransitTestRule;
import org.chromium.chrome.test.transit.page.WebPageStation;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetContent;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController.SheetState;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetControllerProvider;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetTestSupport;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetType;
import org.chromium.components.browser_ui.bottomsheet.UserCriticalFeature;
import org.chromium.content_public.browser.test.util.TouchCommon;
import org.chromium.ui.base.DeviceFormFactor;
import org.chromium.url.GURL;

import java.util.Arrays;
import java.util.Collections;

/**
 * Integration tests for the Touch To Fill component check that the calls to the Touch To Fill API
 * end up rendering a View.
 */
@RunWith(ChromeJUnit4ClassRunner.class)
@Batch(Batch.PER_CLASS)
@DisableIf.Device(DeviceFormFactor.DESKTOP) // https://crbug.com/562626839
public class TouchToFillPasswordManagerIntegrationTest {
    private static GURL sExampleUrl;
    private static final String EXAMPLE_DISPLAY_ORIGIN = "www.example.xyz";
    private static final String MOBILE_URL = "https://m.example.xyz";
    private static Credential sAna;
    private static Credential sBob;
    private static WebauthnCredential sCam;

    private TouchToFillComponent mTouchToFill;

    @Mock private TouchToFillComponent.Delegate mMockBridge;

    @Mock private BottomSheetFocusHelper mMockFocusHelper;

    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Rule public FakeTimeTestRule mFakeTimeTestRule = new FakeTimeTestRule();

    @Rule
    public FreshCtaTransitTestRule mActivityTestRule =
            ChromeTransitTestRules.freshChromeTabbedActivityRule();

    private BottomSheetController mBottomSheetController;
    private WebPageStation mPage;

    @Before
    public void setUp() throws InterruptedException {
        sExampleUrl = new GURL("https://www.example.xyz");
        // TODO(crbug.com/40549331): Migrate Credential to GURL.
        sAna =
                new Credential.Builder()
                        .setUsername("Ana")
                        .setPassword("S3cr3t")
                        .setFormattedUsername("Ana")
                        .setOriginUrl(sExampleUrl.getSpec())
                        .setDisplayName("example.xyz")
                        .setMatchType(GetLoginMatchType.EXACT)
                        .setLastUsedMsSinceEpoch(0)
                        .build();
        sBob =
                new Credential.Builder()
                        .setUsername("Bob")
                        .setPassword("*****")
                        .setFormattedUsername("Bob")
                        .setOriginUrl(MOBILE_URL)
                        .setDisplayName("m.example.xyz")
                        .setMatchType(GetLoginMatchType.PSL)
                        .setLastUsedMsSinceEpoch(0)
                        .build();
        sCam =
                new WebauthnCredential(
                        "example.net", new byte[] {1}, new byte[] {2}, "cam@example.net");

        mPage = mActivityTestRule.startOnBlankPage();
        runOnUiThreadBlocking(
                () -> {
                    mTouchToFill = new TouchToFillPasswordManagerCoordinator();
                    mBottomSheetController =
                            BottomSheetControllerProvider.from(
                                    mActivityTestRule.getActivity().getWindowAndroid());
                    mTouchToFill.initialize(
                            mActivityTestRule.getActivity(),
                            mActivityTestRule.getProfile(false),
                            mBottomSheetController,
                            mMockBridge,
                            mMockFocusHelper);
                });
    }

    @After
    public void tearDown() {
        runOnUiThreadBlocking(() -> mTouchToFill.cleanUp());
    }

    @Test
    @MediumTest
    @DisableIf.Build(sdk_equals = 34)
    public void testConsumesGenericMotionEventsToPreventMouseClicksThroughSheet() {
        runOnUiThreadBlocking(
                () -> {
                    mTouchToFill.showCredentials(
                            sExampleUrl,
                            EXAMPLE_DISPLAY_ORIGIN,
                            true,
                            Collections.singletonList(sAna),
                            /* triggerSubmission= */ false,
                            /* showHybridPasskeyOption= */ false,
                            /* showCredManEntry= */ false);
                });
        BottomSheetTestSupport.waitForOpen(mBottomSheetController);
        assertThat(singleMouseClickView(getCredentials())).isTrue();
    }

    @Test
    @MediumTest
    public void testClickingSuggestionsTriggersCallback() {
        runOnUiThreadBlocking(
                () -> {
                    mTouchToFill.showCredentials(
                            sExampleUrl,
                            EXAMPLE_DISPLAY_ORIGIN,
                            true,
                            Collections.singletonList(sAna),
                            /* triggerSubmission= */ false,
                            /* showHybridPasskeyOption= */ false,
                            /* showCredManEntry= */ false);
                });
        BottomSheetTestSupport.waitForOpen(mBottomSheetController);

        pollUiThread(() -> getCredentials().getChildAt(1) != null);
        mFakeTimeTestRule.advanceMillis(POTENTIALLY_UNINTENDED_INPUT_THRESHOLD_MS);
        TouchCommon.singleClickView(getCredentials().getChildAt(1));

        waitForEvent(mMockBridge).onCredentialSelected(sAna);
        verify(mMockBridge, never()).onDismissed();
    }

    @Test
    @MediumTest
    public void testClickingWebAuthnCredentialTriggersCallback() {
        runOnUiThreadBlocking(
                () -> {
                    mTouchToFill.showCredentials(
                            sExampleUrl,
                            EXAMPLE_DISPLAY_ORIGIN,
                            true,
                            Arrays.asList(sCam, sAna),
                            /* triggerSubmission= */ false,
                            /* showHybridPasskeyOption= */ false,
                            /* showCredManEntry= */ false);
                });
        BottomSheetTestSupport.waitForOpen(mBottomSheetController);

        pollUiThread(() -> getCredentials().getChildAt(1) != null);
        mFakeTimeTestRule.advanceMillis(POTENTIALLY_UNINTENDED_INPUT_THRESHOLD_MS);
        TouchCommon.singleClickView(getCredentials().getChildAt(1));

        waitForEvent(mMockBridge).onWebAuthnCredentialSelected(sCam);
        verify(mMockBridge, never()).onDismissed();
    }

    @Test
    @MediumTest
    public void testClickingButtonTriggersCallback() {
        runOnUiThreadBlocking(
                () -> {
                    mTouchToFill.showCredentials(
                            sExampleUrl,
                            EXAMPLE_DISPLAY_ORIGIN,
                            true,
                            Collections.singletonList(sAna),
                            /* triggerSubmission= */ false,
                            /* showHybridPasskeyOption= */ false,
                            /* showCredManEntry= */ false);
                });
        BottomSheetTestSupport.waitForOpen(mBottomSheetController);

        pollUiThread(() -> getCredentials().getChildAt(2) != null);
        mFakeTimeTestRule.advanceMillis(POTENTIALLY_UNINTENDED_INPUT_THRESHOLD_MS);
        TouchCommon.singleClickView(getCredentials().getChildAt(2));

        waitForEvent(mMockBridge).onCredentialSelected(sAna);
        verify(mMockBridge, never()).onDismissed();
    }

    @Test
    @MediumTest
    public void testBackDismissesAndCallsCallback() {
        runOnUiThreadBlocking(
                () -> {
                    mTouchToFill.showCredentials(
                            sExampleUrl,
                            EXAMPLE_DISPLAY_ORIGIN,
                            true,
                            Arrays.asList(sAna, sBob),
                            /* triggerSubmission= */ false,
                            /* showHybridPasskeyOption= */ false,
                            /* showCredManEntry= */ false);
                });
        BottomSheetTestSupport.waitForOpen(mBottomSheetController);

        Espresso.pressBack();

        waitForEvent(mMockBridge).onDismissed();
        verify(mMockBridge, never()).onCredentialSelected(any());
    }

    @Test
    @MediumTest
    public void testClickingManagePasswordsTriggersCallback() {
        runOnUiThreadBlocking(
                () -> {
                    mTouchToFill.showCredentials(
                            sExampleUrl,
                            EXAMPLE_DISPLAY_ORIGIN,
                            true,
                            Collections.singletonList(sAna),
                            /* triggerSubmission= */ false,
                            /* showHybridPasskeyOption= */ false,
                            /* showCredManEntry= */ false);
                });
        BottomSheetTestSupport.waitForOpen(mBottomSheetController);

        BottomSheetTestSupport sheetSupport = new BottomSheetTestSupport(mBottomSheetController);

        // Swipe the sheet up to its full state in order to see the 'Manage Passwords' button.
        runOnUiThreadBlocking(
                () -> {
                    sheetSupport.setSheetState(SheetState.FULL, false);
                });

        pollUiThread(() -> getManagePasswordsButton() != null);
        mFakeTimeTestRule.advanceMillis(POTENTIALLY_UNINTENDED_INPUT_THRESHOLD_MS);
        TouchCommon.singleClickView(getManagePasswordsButton());
        waitForEvent(mMockBridge).onManagePasswordsSelected(/* passkeysShown= */ false);
        verify(mMockBridge, never()).onDismissed();
        verify(mMockBridge, never()).onCredentialSelected(any());
    }

    @Test
    @MediumTest
    @Restriction({RESTRICTION_TYPE_NON_AUTO}) // Flaky test: https://crbug.com/465185902
    public void testClickingHybridButtonTriggersCallback() {
        runOnUiThreadBlocking(
                () -> {
                    mTouchToFill.showCredentials(
                            sExampleUrl,
                            EXAMPLE_DISPLAY_ORIGIN,
                            true,
                            Collections.singletonList(sAna),
                            /* triggerSubmission= */ false,
                            /* showHybridPasskeyOption= */ true,
                            /* showCredManEntry= */ false);
                });
        BottomSheetTestSupport.waitForOpen(mBottomSheetController);

        BottomSheetTestSupport sheetSupport = new BottomSheetTestSupport(mBottomSheetController);

        // Swipe the sheet up to its full state in order to see the 'Use a Passkey on a Different
        // Device' button.
        runOnUiThreadBlocking(
                () -> {
                    sheetSupport.setSheetState(SheetState.FULL, false);
                });

        pollUiThread(() -> getHybridSignInButton() != null);
        mFakeTimeTestRule.advanceMillis(POTENTIALLY_UNINTENDED_INPUT_THRESHOLD_MS);
        TouchCommon.singleClickView(getHybridSignInButton());
        waitForEvent(mMockBridge).onHybridSignInSelected();
        verify(mMockBridge, never()).onDismissed();
        verify(mMockBridge, never()).onCredentialSelected(any());
    }

    @Test
    @MediumTest
    @SuppressLint("SetTextI18n")
    @DisabledTest(message = "crbug.com/515482528")
    public void testShowsAfterPreviousSheetDismissal() throws Exception {
        BottomSheetContent otherBottomSheetContent =
                runOnUiThreadBlocking(
                        () -> {
                            TextView highPriorityBottomSheetContentView =
                                    new TextView(mActivityTestRule.getActivity());
                            highPriorityBottomSheetContentView.setText(
                                    "Another bottom sheet content");
                            BottomSheetContent content =
                                    new BottomSheetContent() {
                                        @Override
                                        public View getContentView() {
                                            return highPriorityBottomSheetContentView;
                                        }

                                        @Nullable
                                        @Override
                                        public View getToolbarView() {
                                            return null;
                                        }

                                        @Override
                                        public int getVerticalScrollOffset() {
                                            return 0;
                                        }

                                        @Override
                                        public void destroy() {}

                                        @Override
                                        public BottomSheetType getSheetType() {
                                            return new BottomSheetType.Builder()
                                                    .setUserCritical(
                                                            UserCriticalFeature
                                                                    .TOUCH_TO_FILL_PASSWORD_MANAGER)
                                                    .build();
                                        }

                                        @Override
                                        public int getPriority() {
                                            return ContentPriority.HIGH;
                                        }

                                        @Override
                                        public boolean swipeToDismissEnabled() {
                                            return false;
                                        }

                                        @Override
                                        public @NonNull String getSheetContentDescription(
                                                Context context) {
                                            return "";
                                        }

                                        @Override
                                        public @StringRes int
                                                getSheetHalfHeightAccessibilityStringId() {
                                            return Resources.ID_NULL;
                                        }

                                        @Override
                                        public @StringRes int
                                                getSheetFullHeightAccessibilityStringId() {
                                            return Resources.ID_NULL;
                                        }

                                        @Override
                                        public @StringRes int
                                                getSheetClosedAccessibilityStringId() {
                                            return Resources.ID_NULL;
                                        }

                                        @Override
                                        public int getPeekHeight() {
                                            return HeightMode.DEFAULT;
                                        }
                                    };
                            mBottomSheetController.requestShowContent(
                                    content, /* animate= */ false);
                            return content;
                        });
        pollUiThread(() -> getBottomSheetState() == SheetState.PEEK);
        Espresso.onView(withText("Another bottom sheet content")).check(matches(isDisplayed()));

        // Show TTF.
        runOnUiThreadBlocking(
                () -> {
                    mTouchToFill.showCredentials(
                            sExampleUrl,
                            EXAMPLE_DISPLAY_ORIGIN,
                            true,
                            Arrays.asList(sAna, sBob),
                            /* triggerSubmission= */ false,
                            /* showHybridPasskeyOption= */ false,
                            /* showCredManEntry= */ false);
                });
        // Other sheet content is still displayed.
        Espresso.onView(withText("Another bottom sheet content")).check(matches(isDisplayed()));

        // Hide other bottom sheet content.
        runOnUiThreadBlocking(
                () ->
                        mBottomSheetController.hideContent(
                                otherBottomSheetContent, /* animate= */ false));

        // Wait for TTF to open.
        BottomSheetTestSupport.waitForOpen(mBottomSheetController);
        pollUiThread(() -> getCredentials().getChildAt(1) != null);
        // Click on the credential and verify that the credential was selected.
        mFakeTimeTestRule.advanceMillis(POTENTIALLY_UNINTENDED_INPUT_THRESHOLD_MS);
        TouchCommon.singleClickView(getCredentials().getChildAt(1));
        waitForEvent(mMockBridge).onCredentialSelected(sAna);
    }

    @Test
    @MediumTest
    public void testClickingMorePasskeysTriggersCallback() {
        runOnUiThreadBlocking(
                () -> {
                    mTouchToFill.showCredentials(
                            sExampleUrl,
                            EXAMPLE_DISPLAY_ORIGIN,
                            true,
                            Collections.singletonList(sAna),
                            /* triggerSubmission= */ false,
                            /* showHybridPasskeyOption= */ false,
                            /* showCredManEntry= */ true);
                });
        BottomSheetTestSupport.waitForOpen(mBottomSheetController);

        BottomSheetTestSupport sheetSupport = new BottomSheetTestSupport(mBottomSheetController);

        // Swipe the sheet up to its full state in order to see the 'Use a Passkey on a Different
        // Device' button.
        runOnUiThreadBlocking(() -> sheetSupport.setSheetState(SheetState.FULL, false));

        mFakeTimeTestRule.advanceMillis(POTENTIALLY_UNINTENDED_INPUT_THRESHOLD_MS);
        waitForView(withId(R.id.more_passkeys_label)).click();
        waitForEvent(mMockBridge).onShowMorePasskeysSelected();
        verify(mMockBridge, never()).onDismissed();
        verify(mMockBridge, never()).onCredentialSelected(any());
    }

    private RecyclerView getCredentials() {
        return mActivityTestRule.getActivity().findViewById(R.id.sheet_item_list);
    }

    private TextView getManagePasswordsButton() {
        return mActivityTestRule
                .getActivity()
                .findViewById(R.id.touch_to_fill_sheet_manage_passwords);
    }

    private TextView getHybridSignInButton() {
        return mActivityTestRule
                .getActivity()
                .findViewById(R.id.touch_to_fill_sheet_use_passkeys_other_device);
    }

    public static <T> T waitForEvent(T mock) {
        return verify(
                mock,
                timeout(ScalableTimeout.scaleTimeout(CriteriaHelper.DEFAULT_MAX_TIME_TO_POLL)));
    }

    private @SheetState int getBottomSheetState() {
        return mBottomSheetController.getSheetState();
    }
}
