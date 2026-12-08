// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.sync.ui;

import static androidx.test.espresso.intent.Intents.intended;
import static androidx.test.espresso.matcher.ViewMatchers.withId;
import static androidx.test.espresso.matcher.ViewMatchers.withText;

import static org.hamcrest.CoreMatchers.allOf;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyBoolean;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.Mockito.description;
import static org.mockito.Mockito.doAnswer;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.verify;

import static org.chromium.base.test.transit.ViewFinder.waitForView;

import android.app.PendingIntent;
import android.content.Context;
import android.content.Intent;
import android.view.ViewGroup;

import androidx.annotation.Nullable;
import androidx.fragment.app.Fragment;
import androidx.test.espresso.intent.Intents;
import androidx.test.espresso.intent.matcher.IntentMatchers;
import androidx.test.filters.LargeTest;
import androidx.test.runner.lifecycle.Stage;

import org.hamcrest.Matcher;
import org.junit.Assert;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;

import org.chromium.base.ContextUtils;
import org.chromium.base.ThreadUtils;
import org.chromium.base.test.util.ApplicationTestUtils;
import org.chromium.base.test.util.CommandLineFlags;
import org.chromium.base.test.util.Criteria;
import org.chromium.base.test.util.CriteriaHelper;
import org.chromium.base.test.util.DoNotBatch;
import org.chromium.base.test.util.Feature;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.base.test.util.Matchers;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.document.ChromeLauncherActivity;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.flags.ChromeSwitches;
import org.chromium.chrome.browser.password_manager.PasswordManagerUtilBridge;
import org.chromium.chrome.browser.password_manager.PasswordManagerUtilBridgeJni;
import org.chromium.chrome.browser.settings.SettingsActivity;
import org.chromium.chrome.browser.settings.SettingsInTab;
import org.chromium.chrome.browser.settings.SettingsIntentUtil;
import org.chromium.chrome.browser.sync.FakeSyncServiceImpl;
import org.chromium.chrome.browser.sync.SyncSettingsUtils;
import org.chromium.chrome.browser.sync.SyncTestRule;
import org.chromium.chrome.browser.sync.settings.ManageSyncSettings;
import org.chromium.chrome.test.ChromeJUnit4ClassRunner;
import org.chromium.chrome.test.transit.ChromeTransitTestRules;
import org.chromium.chrome.test.transit.FreshCtaTransitTestRule;
import org.chromium.chrome.test.util.ChromeRenderTestRule;
import org.chromium.components.embedder_support.util.UrlConstants;
import org.chromium.components.messages.DismissReason;
import org.chromium.components.messages.MessageBannerProperties;
import org.chromium.components.messages.MessageDispatcher;
import org.chromium.components.sync.BookmarksLimitExceededHelpClickedSource;
import org.chromium.components.sync.UserActionableError;
import org.chromium.google_apis.gaia.DeviceManagementErrorDetails;
import org.chromium.google_apis.gaia.GoogleServiceAuthError;
import org.chromium.google_apis.gaia.GoogleServiceAuthErrorState;
import org.chromium.ui.modelutil.PropertyModel;
import org.chromium.ui.test.util.BlankUiTestActivity;

import java.io.IOException;

/** Test suites for {@link SyncErrorMessage}. */
@RunWith(ChromeJUnit4ClassRunner.class)
@DoNotBatch(reason = "TODO(crbug.com/40743432): SyncTestRule doesn't support batching.")
@CommandLineFlags.Add({ChromeSwitches.DISABLE_FIRST_RUN_EXPERIENCE})
public class SyncErrorMessageTest {

    @Mock private PasswordManagerUtilBridge.Natives mPasswordManagerUtilBridgeJniMock;
    @Mock private MessageDispatcher mMessageDispatcher;
    private FakeSyncServiceImpl mFakeSyncServiceImpl;
    private final Context mContext = ContextUtils.getApplicationContext();

    @Rule public final MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Rule(order = 0)
    public final SyncTestRule mSyncTestRule =
            new SyncTestRule() {
                @Override
                protected FakeSyncServiceImpl createSyncServiceImpl() {
                    return new FakeSyncServiceImpl();
                }
            };

    @Rule(order = 1)
    public final FreshCtaTransitTestRule mCtaTestRule =
            ChromeTransitTestRules.freshChromeTabbedActivityRule();

    private static final int RENDER_TEST_REVISION = 3;
    private static final String RENDER_TEST_DESCRIPTION = "Sync error message for identity errors.";

    @Rule
    public final ChromeRenderTestRule mRenderTestRule =
            ChromeRenderTestRule.Builder.withPublicCorpus()
                    .setRevision(RENDER_TEST_REVISION)
                    .setDescription(RENDER_TEST_DESCRIPTION)
                    .setBugComponent(ChromeRenderTestRule.Component.SERVICES_SYNC)
                    .build();

    @Before
    public void setUp() {
        mCtaTestRule.startOnBlankPage();
        PasswordManagerUtilBridgeJni.setInstanceForTesting(mPasswordManagerUtilBridgeJniMock);
        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        SyncErrorMessageImpressionTracker.resetLastShownTime(
                                mCtaTestRule.getProfile(false)));
        mFakeSyncServiceImpl = (FakeSyncServiceImpl) mSyncTestRule.getSyncService();
        SyncErrorMessage.setMessageDispatcherForTesting(mMessageDispatcher);
        doAnswer(
                        (invocation) -> {
                            PropertyModel model = invocation.getArgument(0);
                            int dismissReason = invocation.getArgument(1);
                            model.get(MessageBannerProperties.ON_DISMISSED).onResult(dismissReason);
                            return null;
                        })
                .when(mMessageDispatcher)
                .dismissMessage(any(), anyInt());
    }

    @Test
    @LargeTest
    public void testSyncErrorMessageShownForAuthErrorForSignedInUsers() throws Exception {
        HistogramWatcher watchIdentityErrorMessageShownHistogram =
                HistogramWatcher.newSingleRecordWatcher(
                        "Sync.IdentityErrorMessage.AuthError",
                        SyncSettingsUtils.ErrorUiAction.SHOWN);

        // Sign in.
        mSyncTestRule.setUpAccountAndSignInForTesting();
        mFakeSyncServiceImpl.setAuthError(
                new GoogleServiceAuthError(GoogleServiceAuthErrorState.INVALID_GAIA_CREDENTIALS));
        mCtaTestRule.loadUrl(UrlConstants.VERSION_URL);
        verifyHasShownMessage();
        watchIdentityErrorMessageShownHistogram.assertExpected();

        // Resolving the error should dismiss the current message.
        mFakeSyncServiceImpl.setAuthError(
                new GoogleServiceAuthError(GoogleServiceAuthErrorState.NONE));
        verifyHasDismissedMessage();
    }

    @Test
    @LargeTest
    public void testSyncErrorMessageShownForDeviceManagementErrorForSignedInUsers()
            throws Exception {
        HistogramWatcher watchIdentityErrorMessageShownHistogram =
                HistogramWatcher.newSingleRecordWatcher(
                        "Sync.IdentityErrorMessage.DeviceManagementError",
                        SyncSettingsUtils.ErrorUiAction.SHOWN);

        // Sign in.
        mSyncTestRule.setUpAccountAndSignInForTesting();
        PendingIntent pendingIntent =
                PendingIntent.getActivity(
                        ContextUtils.getApplicationContext(),
                        0,
                        new Intent(),
                        PendingIntent.FLAG_IMMUTABLE);
        mFakeSyncServiceImpl.setAuthError(
                GoogleServiceAuthError.fromDeviceManagementError(
                        new DeviceManagementErrorDetails(pendingIntent)));
        mCtaTestRule.loadUrl(UrlConstants.VERSION_URL);
        verifyHasShownMessage();
        watchIdentityErrorMessageShownHistogram.assertExpected();

        // Resolving the error should dismiss the current message.
        mFakeSyncServiceImpl.setAuthError(
                new GoogleServiceAuthError(GoogleServiceAuthErrorState.NONE));
        verifyHasDismissedMessage();
    }

    @Test
    @LargeTest
    public void testSyncErrorMessageShownForPassphraseRequiredForSignedInUsers() throws Exception {
        HistogramWatcher watchIdentityErrorMessageShownHistogram =
                HistogramWatcher.newSingleRecordWatcher(
                        "Sync.IdentityErrorMessage.PassphraseRequired",
                        SyncSettingsUtils.ErrorUiAction.SHOWN);

        // Sign in.
        mSyncTestRule.setUpAccountAndSignInForTesting();
        mFakeSyncServiceImpl.setEngineInitialized(true);
        mFakeSyncServiceImpl.setPassphraseRequiredForPreferredDataTypes(true);
        mCtaTestRule.loadUrl(UrlConstants.VERSION_URL);
        verifyHasShownMessage();
        watchIdentityErrorMessageShownHistogram.assertExpected();

        // Resolving the error should dismiss the current message.
        mFakeSyncServiceImpl.setPassphraseRequiredForPreferredDataTypes(false);
        verifyHasDismissedMessage();
    }

    @Test
    @LargeTest
    public void testSyncErrorMessageShownForClientOutOfDateForSignedInUsers() throws Exception {
        HistogramWatcher watchIdentityErrorMessageShownHistogram =
                HistogramWatcher.newSingleRecordWatcher(
                        "Sync.IdentityErrorMessage.ClientOutOfDate",
                        SyncSettingsUtils.ErrorUiAction.SHOWN);

        // Sign in.
        mSyncTestRule.setUpAccountAndSignInForTesting();
        mFakeSyncServiceImpl.setRequiresClientUpgrade(true);
        mCtaTestRule.loadUrl(UrlConstants.VERSION_URL);
        verifyHasShownMessage();
        watchIdentityErrorMessageShownHistogram.assertExpected();

        // Not possible to resolve this error from within chrome unlike the other
        // SyncErrorMessage-s.
    }

    @Test
    @LargeTest
    public void testSyncErrorMessageShownForTrustedVaultKeyRequiredForSignedInUsers()
            throws Exception {
        HistogramWatcher watchIdentityErrorMessageShownHistogram =
                HistogramWatcher.newSingleRecordWatcher(
                        "Sync.IdentityErrorMessage.TrustedVaultKeyRequiredForPasswords",
                        SyncSettingsUtils.ErrorUiAction.SHOWN);

        // Sign in.
        mSyncTestRule.setUpAccountAndSignInForTesting();
        mFakeSyncServiceImpl.setEngineInitialized(true);
        mFakeSyncServiceImpl.setTrustedVaultKeyRequiredForPreferredDataTypes(true);
        mCtaTestRule.loadUrl(UrlConstants.VERSION_URL);
        verifyHasShownMessage();
        watchIdentityErrorMessageShownHistogram.assertExpected();

        // Resolving the error should dismiss the current message.
        mFakeSyncServiceImpl.setTrustedVaultKeyRequiredForPreferredDataTypes(false);
        verifyHasDismissedMessage();
    }

    @Test
    @LargeTest
    @DisableFeatures({ChromeFeatureList.SYNC_TRUSTED_VAULT_ERROR_MESSAGE_DURATION})
    public void testSyncErrorMessageToUnlockVaultSuppressedAfterTimer() throws Exception {
        ArgumentCaptor<PropertyModel> modelCaptor = ArgumentCaptor.forClass(PropertyModel.class);

        // Sign in.
        mSyncTestRule.setUpAccountAndSignInForTesting();
        mFakeSyncServiceImpl.setEngineInitialized(true);
        mFakeSyncServiceImpl.setTrustedVaultKeyRequiredForPreferredDataTypes(true);
        mCtaTestRule.loadUrl(UrlConstants.VERSION_URL);

        // Verify the correct message gets shown.
        verify(mMessageDispatcher).enqueueWindowScopedMessage(modelCaptor.capture(), anyBoolean());
        PropertyModel model = modelCaptor.getValue();
        Assert.assertEquals(
                mContext.getString(R.string.password_sync_trusted_vault_error_title),
                model.get(MessageBannerProperties.TITLE));
        Assert.assertEquals(
                mContext.getString(R.string.password_sync_trusted_vault_error_hint),
                model.get(MessageBannerProperties.DESCRIPTION));
        Assert.assertEquals(
                mContext.getString(R.string.identity_error_card_button_get),
                model.get(MessageBannerProperties.PRIMARY_BUTTON_TEXT));

        // The message was dismissed by the timer.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    model.get(MessageBannerProperties.ON_DISMISSED).onResult(DismissReason.TIMER);
                });

        Assert.assertFalse(
                ThreadUtils.runOnUiThreadBlocking(
                        () -> {
                            return SyncErrorMessageImpressionTracker.canShowNow(
                                    mCtaTestRule.getProfile(false));
                        }));
    }

    @Test
    @LargeTest
    @EnableFeatures({ChromeFeatureList.SYNC_TRUSTED_VAULT_ERROR_MESSAGE_DURATION})
    public void testSyncErrorMessageToUnlockVaultShowsAgainWithoutDismissal() throws Exception {
        ArgumentCaptor<PropertyModel> modelCaptor = ArgumentCaptor.forClass(PropertyModel.class);

        // Sign in.
        mSyncTestRule.setUpAccountAndSignInForTesting();
        mFakeSyncServiceImpl.setEngineInitialized(true);
        mFakeSyncServiceImpl.setTrustedVaultKeyRequiredForPreferredDataTypes(true);
        mCtaTestRule.loadUrl(UrlConstants.VERSION_URL);

        // Verify the correct message gets shown.
        verify(mMessageDispatcher).enqueueWindowScopedMessage(modelCaptor.capture(), anyBoolean());
        PropertyModel model = modelCaptor.getValue();
        Assert.assertEquals(
                mContext.getString(R.string.password_sync_trusted_vault_error_title),
                model.get(MessageBannerProperties.TITLE));
        Assert.assertEquals(
                mContext.getString(R.string.password_sync_trusted_vault_error_hint),
                model.get(MessageBannerProperties.DESCRIPTION));
        Assert.assertEquals(
                mContext.getString(R.string.identity_error_card_button_get),
                model.get(MessageBannerProperties.PRIMARY_BUTTON_TEXT));
        Assert.assertEquals(
                SyncErrorMessage.UNLOCK_VAULT_MESSAGE_DURATION,
                model.get(MessageBannerProperties.DISMISSAL_DURATION));

        // The message was dismissed by the timer.

        // The message was dismissed by the timer.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    model.get(MessageBannerProperties.ON_DISMISSED).onResult(DismissReason.TIMER);
                });

        Assert.assertTrue(
                ThreadUtils.runOnUiThreadBlocking(
                        () -> {
                            return SyncErrorMessageImpressionTracker.canShowNow(
                                    mCtaTestRule.getProfile(false));
                        }));
    }

    @Test
    @LargeTest
    public void testSyncErrorMessageShownForTrustedVaultRecoverabilityDegradedForSignedInUsers()
            throws Exception {
        HistogramWatcher watchIdentityErrorMessageShownHistogram =
                HistogramWatcher.newSingleRecordWatcher(
                        "Sync.IdentityErrorMessage.TrustedVaultRecoverabilityDegradedForPasswords",
                        SyncSettingsUtils.ErrorUiAction.SHOWN);

        // Sign in.
        mSyncTestRule.setUpAccountAndSignInForTesting();
        mFakeSyncServiceImpl.setEngineInitialized(true);
        mFakeSyncServiceImpl.setTrustedVaultRecoverabilityDegraded(true);
        mCtaTestRule.loadUrl(UrlConstants.VERSION_URL);
        verifyHasShownMessage();
        watchIdentityErrorMessageShownHistogram.assertExpected();

        // Resolving the error should dismiss the current message.
        mFakeSyncServiceImpl.setTrustedVaultRecoverabilityDegraded(false);
        verifyHasDismissedMessage();
    }

    @Test
    @LargeTest
    public void testSyncErrorMessageShownForBookmarksLimitExceededForSignedInUsers()
            throws Exception {
        HistogramWatcher watchIdentityErrorMessageShownHistogram =
                HistogramWatcher.newSingleRecordWatcher(
                        "Sync.IdentityErrorMessage.BookmarkLimitReached",
                        SyncSettingsUtils.ErrorUiAction.SHOWN);

        // Sign in.
        mSyncTestRule.setUpAccountAndSignInForTesting();
        mFakeSyncServiceImpl.setBookmarksLimitExceeded(true);
        mCtaTestRule.loadUrl(UrlConstants.VERSION_URL);
        verifyHasShownMessage();
        watchIdentityErrorMessageShownHistogram.assertExpected();

        // Resolving the error should dismiss the current message.
        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        mFakeSyncServiceImpl.acknowledgeBookmarksLimitExceededError(
                                BookmarksLimitExceededHelpClickedSource.SYNC_ERROR_MESSAGE));
        verifyHasDismissedMessage();
        Assert.assertEquals(
                (long) UserActionableError.NONE,
                (long)
                        ThreadUtils.runOnUiThreadBlocking(
                                () -> mFakeSyncServiceImpl.getUserActionableError()));
    }

    @Test
    @LargeTest
    public void testSyncErrorMessageNotShownWhenNoErrorForSignedInUsers() throws Exception {
        // Sign in.
        mSyncTestRule.setUpAccountAndSignInForTesting();
        mFakeSyncServiceImpl.setEngineInitialized(true);
        mFakeSyncServiceImpl.setAuthError(
                new GoogleServiceAuthError(GoogleServiceAuthErrorState.NONE));
        mFakeSyncServiceImpl.setPassphraseRequiredForPreferredDataTypes(false);
        mFakeSyncServiceImpl.setRequiresClientUpgrade(false);

        mCtaTestRule.loadUrl(UrlConstants.VERSION_URL);
        verifyHasNeverShownMessage();
    }

    @Test
    @LargeTest
    public void testSyncErrorMessageNotShownForUpmBackendOutdatedSignedInUsers() {
        // Sign in.
        mFakeSyncServiceImpl.setRequiresUpmBackendUpgrade(true);
        mSyncTestRule.setUpAccountAndSignInForTesting();
        @UserActionableError
        int syncError =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> {
                            return SyncSettingsUtils.getSyncError(
                                    mCtaTestRule.getProfile(/* incognito= */ false));
                        });
        Assert.assertEquals(UserActionableError.NEEDS_UPM_BACKEND_UPGRADE, syncError);

        mCtaTestRule.loadUrl(UrlConstants.VERSION_URL);
        verifyHasNeverShownMessage();
    }

    @Test
    @LargeTest
    @Feature("RenderTest")
    public void testSyncErrorMessageForAuthErrorViewForSignedInUsers() throws IOException {
        SyncErrorMessage.setMessageDispatcherForTesting(null);
        // Sign in.
        mSyncTestRule.setUpAccountAndSignInForTesting();
        mFakeSyncServiceImpl.setAuthError(
                new GoogleServiceAuthError(GoogleServiceAuthErrorState.INVALID_GAIA_CREDENTIALS));
        mCtaTestRule.loadUrl(UrlConstants.VERSION_URL);
        ViewGroup view = mCtaTestRule.getActivity().findViewById(R.id.message_container);
        // Wait until the message ui is shown.
        CriteriaHelper.pollUiThread(() -> Criteria.checkThat(view.getChildCount(), Matchers.is(1)));
        mRenderTestRule.render(view, "identity_error_message_auth_error");
    }

    @Test
    @LargeTest
    @Feature("RenderTest")
    public void testSyncErrorMessageForDeviceManagementErrorViewForSignedInUsers()
            throws IOException {
        SyncErrorMessage.setMessageDispatcherForTesting(null);
        // Sign in.
        mSyncTestRule.setUpAccountAndSignInForTesting();
        PendingIntent pendingIntent =
                PendingIntent.getActivity(mContext, 0, new Intent(), PendingIntent.FLAG_IMMUTABLE);
        mFakeSyncServiceImpl.setAuthError(
                GoogleServiceAuthError.fromDeviceManagementError(
                        new DeviceManagementErrorDetails(pendingIntent)));

        mCtaTestRule.loadUrl(UrlConstants.VERSION_URL);

        ViewGroup view = mCtaTestRule.getActivity().findViewById(R.id.message_container);
        // Wait until the message ui is shown.
        CriteriaHelper.pollUiThread(() -> Criteria.checkThat(view.getChildCount(), Matchers.is(1)));
        mRenderTestRule.render(view, "identity_error_message_device_management_error");
    }

    @Test
    @LargeTest
    @Feature("RenderTest")
    public void testSyncErrorMessageForPassphraseRequiredViewForSignedInUsers() throws IOException {
        SyncErrorMessage.setMessageDispatcherForTesting(null);
        // Sign in.
        mSyncTestRule.setUpAccountAndSignInForTesting();
        mFakeSyncServiceImpl.setEngineInitialized(true);
        mFakeSyncServiceImpl.setPassphraseRequiredForPreferredDataTypes(true);
        mCtaTestRule.loadUrl(UrlConstants.VERSION_URL);
        ViewGroup view = mCtaTestRule.getActivity().findViewById(R.id.message_container);
        // Wait until the message ui is shown.
        CriteriaHelper.pollUiThread(() -> Criteria.checkThat(view.getChildCount(), Matchers.is(1)));
        mRenderTestRule.render(view, "identity_error_message_passphrase_required");
    }

    @Test
    @LargeTest
    @Feature("RenderTest")
    public void testSyncErrorMessageForClientOutOfDateViewForSignedInUsers() throws IOException {
        SyncErrorMessage.setMessageDispatcherForTesting(null);
        // Sign in.
        mSyncTestRule.setUpAccountAndSignInForTesting();
        mFakeSyncServiceImpl.setRequiresClientUpgrade(true);
        mCtaTestRule.loadUrl(UrlConstants.VERSION_URL);
        ViewGroup view = mCtaTestRule.getActivity().findViewById(R.id.message_container);
        // Wait until the message ui is shown.
        CriteriaHelper.pollUiThread(() -> Criteria.checkThat(view.getChildCount(), Matchers.is(1)));
        mRenderTestRule.render(view, "identity_error_message_client_out_of_date");
    }

    @Test
    @LargeTest
    public void testActionForDeviceManagementErrorForSignedInUsers() throws Exception {
        SyncErrorMessage.setMessageDispatcherForTesting(null);

        HistogramWatcher histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                "Sync.IdentityErrorMessage.DeviceManagementError",
                                SyncSettingsUtils.ErrorUiAction.SHOWN)
                        .expectIntRecord(
                                "Sync.IdentityErrorMessage.DeviceManagementError",
                                SyncSettingsUtils.ErrorUiAction.BUTTON_CLICKED)
                        .build();

        // Sign in.
        mSyncTestRule.setUpAccountAndSignInForTesting();
        PendingIntent pendingIntent =
                PendingIntent.getActivity(
                        mContext,
                        0,
                        new Intent(mContext, BlankUiTestActivity.class),
                        PendingIntent.FLAG_IMMUTABLE);
        mFakeSyncServiceImpl.setAuthError(
                GoogleServiceAuthError.fromDeviceManagementError(
                        new DeviceManagementErrorDetails(pendingIntent)));

        mCtaTestRule.loadUrl(UrlConstants.VERSION_URL);
        BlankUiTestActivity resolutionActivity =
                ApplicationTestUtils.waitForActivityWithClass(
                        BlankUiTestActivity.class,
                        Stage.CREATED,
                        /* uiThreadTrigger= */ null,
                        /* backgroundThreadTrigger= */ () ->
                                waitForView(
                                                allOf(
                                                        withId(R.id.message_primary_button),
                                                        withText(
                                                                R.string
                                                                        .identity_error_card_button_device_management_error)))
                                        .click());
        ApplicationTestUtils.finishActivity(resolutionActivity);

        CriteriaHelper.pollInstrumentationThread(
                () -> Criteria.checkThat(getSyncErrorMessage(), Matchers.nullValue()));
        histogramWatcher.assertExpected();
    }

    @Test
    @LargeTest
    public void testActionForPassphraseRequiredForSignedInUsers() throws Exception {
        SyncErrorMessage.setMessageDispatcherForTesting(null);

        HistogramWatcher histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                "Sync.IdentityErrorMessage.PassphraseRequired",
                                SyncSettingsUtils.ErrorUiAction.SHOWN)
                        .expectIntRecord(
                                "Sync.IdentityErrorMessage.PassphraseRequired",
                                SyncSettingsUtils.ErrorUiAction.BUTTON_CLICKED)
                        .build();

        // Sign in.
        mSyncTestRule.setUpAccountAndSignInForTesting();
        mFakeSyncServiceImpl.setEngineInitialized(true);
        mFakeSyncServiceImpl.setPassphraseRequiredForPreferredDataTypes(true);
        mCtaTestRule.loadUrl(UrlConstants.VERSION_URL);

        Intents.init();
        waitForView(withText("Enter")).click();
        intended(isSettingsIntentFor(ManageSyncSettings.class));
        Intents.release();

        histogramWatcher.assertExpected();
    }

    @Test
    @LargeTest
    public void testActionForBookmarksLimitExceededForSignedInUsers() throws Exception {
        SyncErrorMessage.setMessageDispatcherForTesting(null);

        HistogramWatcher histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                "Sync.IdentityErrorMessage.BookmarkLimitReached",
                                SyncSettingsUtils.ErrorUiAction.SHOWN)
                        .expectIntRecord(
                                "Sync.IdentityErrorMessage.BookmarkLimitReached",
                                SyncSettingsUtils.ErrorUiAction.BUTTON_CLICKED)
                        .build();

        // Sign in.
        mSyncTestRule.setUpAccountAndSignInForTesting();
        mFakeSyncServiceImpl.setBookmarksLimitExceeded(true);
        mCtaTestRule.loadUrl(UrlConstants.VERSION_URL);

        Intents.init();
        waitForView(withText("Learn more")).click();
        intended(
                IntentMatchers.hasData(SyncSettingsUtils.BOOKMARKS_LIMIT_EXCEEDED_HELP_CENTER_URL));
        Intents.release();

        Assert.assertEquals(
                "The error should be resolved after the user clicks on the button.",
                (long) UserActionableError.NONE,
                (long)
                        ThreadUtils.runOnUiThreadBlocking(
                                () -> mFakeSyncServiceImpl.getUserActionableError()));

        histogramWatcher.assertExpected();
    }

    private void verifyHasShownMessage() {
        verify(
                        mMessageDispatcher,
                        description("Message should be displayed when sync error occurs."))
                .enqueueWindowScopedMessage(any(), anyBoolean());
        Assert.assertNotNull(getSyncErrorMessage());
    }

    private void verifyHasNeverShownMessage() {
        verify(
                        mMessageDispatcher,
                        never().description(
                                        "Message should be never displayed when sync error does not"
                                                + " occur."))
                .enqueueWindowScopedMessage(any(), anyBoolean());
        Assert.assertNull(getSyncErrorMessage());
    }

    private void verifyHasDismissedMessage() {
        verify(
                        mMessageDispatcher,
                        description(
                                "Message should be dismissed when sync error has been resolved."))
                .dismissMessage(any(), anyInt());
        Assert.assertNull(getSyncErrorMessage());
    }

    /**
     * Matches the intent fired to show the given settings fragment. Settings in a tab goes through
     * ChromeLauncherActivity, which re-dispatches the intent to ChromeTabbedActivity, so match the
     * target component too to avoid matching twice.
     */
    private static Matcher<Intent> isSettingsIntentFor(Class<? extends Fragment> fragmentClass) {
        Class<?> expectedActivityClass =
                SettingsInTab.shouldOpenSettingsInTab()
                        ? ChromeLauncherActivity.class
                        : SettingsActivity.class;
        return allOf(
                IntentMatchers.hasComponent(expectedActivityClass.getName()),
                IntentMatchers.hasExtra(
                        SettingsIntentUtil.EXTRA_SHOW_FRAGMENT, fragmentClass.getName()));
    }

    private @Nullable SyncErrorMessage getSyncErrorMessage() {
        return ThreadUtils.runOnUiThreadBlocking(
                () ->
                        SyncErrorMessage.getKeyForTesting()
                                .retrieveDataFromHost(
                                        mCtaTestRule
                                                .getActivity()
                                                .getWindowAndroid()
                                                .getUnownedUserDataHost()));
    }
}
