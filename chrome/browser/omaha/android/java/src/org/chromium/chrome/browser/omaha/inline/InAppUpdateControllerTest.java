// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.omaha.inline;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyBoolean;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.clearInvocations;
import static org.mockito.Mockito.doThrow;
import static org.mockito.Mockito.lenient;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.verifyNoInteractions;
import static org.mockito.Mockito.when;

import android.app.Activity;
import android.content.IntentSender;

import com.google.android.gms.tasks.OnCompleteListener;
import com.google.android.gms.tasks.OnSuccessListener;
import com.google.android.gms.tasks.Task;
import com.google.android.gms.tasks.TaskCompletionSource;
import com.google.android.gms.tasks.Tasks;
import com.google.android.play.core.appupdate.AppUpdateInfo;
import com.google.android.play.core.appupdate.AppUpdateManager;
import com.google.android.play.core.appupdate.AppUpdateOptions;
import com.google.android.play.core.appupdate.testing.FakeAppUpdateManager;
import com.google.android.play.core.install.InstallState;
import com.google.android.play.core.install.InstallStateUpdatedListener;
import com.google.android.play.core.install.model.ActivityResult;
import com.google.android.play.core.install.model.AppUpdateType;
import com.google.android.play.core.install.model.InstallStatus;
import com.google.android.play.core.install.model.UpdateAvailability;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.Captor;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.Robolectric;
import org.robolectric.android.controller.ActivityController;

import org.chromium.base.ActivityState;
import org.chromium.base.ApplicationStatus;
import org.chromium.base.TimeUtils;
import org.chromium.base.supplier.OneshotSupplierImpl;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.RobolectricUtil;
import org.chromium.base.test.util.CommandLineFlags;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.flags.ChromeSwitches;
import org.chromium.chrome.browser.omaha.R;
import org.chromium.chrome.browser.ui.messages.snackbar.Snackbar;
import org.chromium.chrome.browser.ui.messages.snackbar.SnackbarManager;
import org.chromium.components.messages.MessageBannerProperties;
import org.chromium.components.messages.MessageDispatcher;
import org.chromium.components.messages.MessageIdentifier;
import org.chromium.components.messages.PrimaryActionClickBehavior;
import org.chromium.ui.modelutil.PropertyModel;

import java.util.concurrent.TimeUnit;
import java.util.concurrent.atomic.AtomicBoolean;
import java.util.function.Consumer;

/**
 * Sociable module-level tests for the in-app update flow, testing {@link InAppUpdateController},
 * {@link InAppUpdateMessageController}, {@link InAppUpdateSnackbarController}, and {@link
 * InAppUpdatePolicy} interactions.
 */
@RunWith(BaseRobolectricTestRunner.class)
public class InAppUpdateControllerTest {
    private static final String ENABLE_WITH_MIN_STALENESS_3_DAYS =
            ChromeFeatureList.IN_APP_UPDATE_FLOW
                    + ":"
                    + InAppUpdatePolicy.PARAM_DISCOVERY_MIN_STALENESS_DAYS
                    + "/3";

    private static final String ENABLE_PLAY_DIALOG_DISCOVERY =
            ChromeFeatureList.IN_APP_UPDATE_FLOW
                    + ":"
                    + InAppUpdatePolicy.PARAM_DISCOVERY_MODE
                    + "/"
                    + InAppUpdatePolicy.DISCOVERY_MODE_PLAY_DIALOG;

    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private MessageDispatcher mMessageDispatcher;
    @Mock private SnackbarManager mSnackbarManager;
    @Mock private InAppUpdateRestartScheduler mMockRestartScheduler;
    @Captor private ArgumentCaptor<PropertyModel> mMessageModelCaptor;
    @Captor private ArgumentCaptor<Snackbar> mSnackbarCaptor;
    @Captor private ArgumentCaptor<OnSuccessListener<AppUpdateInfo>> mUpdateInfoSuccessCaptor;

    private ActivityController<Activity> mActivityController;
    private Activity mActivity;
    private FakeAppUpdateManager mFakeAppUpdateManager;
    // Outcome of the startup promo flow, or null while the flow has not finished.
    private Boolean mStartupPromoShown = false;
    private OneshotSupplierImpl<Boolean> mPromoShownSupplier;
    private @InAppUpdateDiscoveryEvent @Nullable Integer mDiscoveryUiSkipReason;

    @Before
    public void setUp() {
        InAppUpdatePolicy.resetForTesting();
        InAppUpdateController.resetResumeCooldownForTesting();
        mActivityController = Robolectric.buildActivity(Activity.class).setup();
        mActivityController.windowFocusChanged(true);
        mActivity = mActivityController.get();
        ApplicationStatus.onStateChangeForTesting(mActivity, ActivityState.RESUMED);
        InAppUpdatePolicy.setIsOfficialBuildForTesting(true);
        lenient().when(mSnackbarManager.canShowSnackbar()).thenReturn(true);
        mDiscoveryUiSkipReason = null;

        mFakeAppUpdateManager = new FakeAppUpdateManager(mActivity);
        InAppUpdateController.setAppUpdateManagerForTesting(mFakeAppUpdateManager);
        InAppUpdateRestartScheduler.setInstanceForTesting(mMockRestartScheduler);
    }

    @After
    public void tearDown() {
        if (mActivityController != null && !mActivity.isDestroyed()) {
            mActivityController.destroy();
        }
        InAppUpdateController.setAppUpdateManagerForTesting(null);
        InAppUpdateController.resetResumeCooldownForTesting();
        InAppUpdatePolicy.resetForTesting();
    }

    private InAppUpdateController createController() {
        return createController(mActivity);
    }

    private InAppUpdateController createController(Activity activity) {
        mPromoShownSupplier = new OneshotSupplierImpl<>();
        if (mStartupPromoShown != null) {
            mPromoShownSupplier.set(mStartupPromoShown);
        }
        return new InAppUpdateController(
                activity,
                () -> mMessageDispatcher,
                mPromoShownSupplier,
                () -> mDiscoveryUiSkipReason,
                () -> mSnackbarManager);
    }

    /** Runs the startup check with an update available and returns the enqueued message. */
    private PropertyModel showDiscoveryMessage(InAppUpdateController controller) {
        clearInvocations(mMessageDispatcher);
        setupUpdateAvailable();
        controller.checkAndStartUpdateFlow();
        RobolectricUtil.runAllBackgroundAndUi();
        verify(mMessageDispatcher)
                .enqueueWindowScopedMessage(mMessageModelCaptor.capture(), eq(false));
        return mMessageModelCaptor.getValue();
    }

    /** Taps the "Update" button of the discovery message. */
    private static void tapDiscoveryMessageAction(PropertyModel model) {
        int behavior = model.get(MessageBannerProperties.ON_PRIMARY_ACTION).get();
        assertEquals(PrimaryActionClickBehavior.DISMISS_IMMEDIATELY, behavior);
    }

    private void setupUpdateAvailable() {
        mFakeAppUpdateManager.setUpdateAvailable(999999, AppUpdateType.FLEXIBLE);
    }

    private void setupUpdateDownloading() {
        setupUpdateAvailable();
        AppUpdateInfo info = mFakeAppUpdateManager.getAppUpdateInfo().getResult();
        mFakeAppUpdateManager.startUpdateFlowForResult(
                info,
                mActivity,
                AppUpdateOptions.defaultOptions(AppUpdateType.FLEXIBLE),
                InAppUpdateController.REQUEST_CODE_IN_APP_UPDATE);
        mFakeAppUpdateManager.userAcceptsUpdate();
        mFakeAppUpdateManager.downloadStarts();
    }

    private void setupUpdateDownloaded() {
        setupUpdateDownloading();
        mFakeAppUpdateManager.downloadCompletes();
    }

    private AppUpdateManager setMockManagerReporting(@InstallStatus int installStatus) {
        AppUpdateInfo mockInfo = mock(AppUpdateInfo.class);
        when(mockInfo.installStatus()).thenReturn(installStatus);
        AppUpdateManager mockManager = mock(AppUpdateManager.class);
        when(mockManager.getAppUpdateInfo()).thenReturn(Tasks.forResult(mockInfo));
        InAppUpdateController.setAppUpdateManagerForTesting(mockManager);
        return mockManager;
    }

    private TaskCompletionSource<Void> setupDownloadedWithPendingCompleteUpdate() {
        TaskCompletionSource<Void> source = new TaskCompletionSource<>();
        AppUpdateManager mockManager = setMockManagerReporting(InstallStatus.DOWNLOADED);
        when(mockManager.completeUpdate()).thenReturn(source.getTask());
        return source;
    }

    private void startFlexibleDownload(InAppUpdateController controller) {
        setupUpdateAvailable();
        controller.onMenuItemClicked(null);
        RobolectricUtil.runAllBackgroundAndUi();
        mFakeAppUpdateManager.userAcceptsUpdate();
        mFakeAppUpdateManager.downloadStarts();
    }

    private void withConfigurationChangingActivity(Consumer<ConfigurationChangingActivity> test) {
        ActivityController<ConfigurationChangingActivity> activityController =
                Robolectric.buildActivity(ConfigurationChangingActivity.class).setup();
        try {
            ConfigurationChangingActivity activity = activityController.get();
            ApplicationStatus.onStateChangeForTesting(activity, ActivityState.RESUMED);
            test.accept(activity);
        } finally {
            activityController.destroy();
        }
    }

    @FunctionalInterface
    private interface StartFlowStub {
        void configure(AppUpdateManager mockManager) throws Exception;
    }

    private void assertMenuStartFlowFailure(
            StartFlowStub stub, @InAppUpdateController.DownloadResult int expectedResult)
            throws Exception {
        setupUpdateAvailable();
        AppUpdateInfo info = mFakeAppUpdateManager.getAppUpdateInfo().getResult();

        AppUpdateManager mockManager = mock(AppUpdateManager.class);
        when(mockManager.getAppUpdateInfo()).thenReturn(Tasks.forResult(info));
        stub.configure(mockManager);
        InAppUpdateController.setAppUpdateManagerForTesting(mockManager);

        var watcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                InAppUpdateController.HISTOGRAM_APP_MENU_ACTION,
                                InAppUpdateController.AppMenuAction.INTENT_FALLBACK)
                        .expectIntRecord(
                                InAppUpdateController.HISTOGRAM_DOWNLOAD_RESULT, expectedResult)
                        .build();

        AtomicBoolean fallbackCalled = new AtomicBoolean(false);
        InAppUpdateController controller = createController();
        controller.onMenuItemClicked(() -> fallbackCalled.set(true));
        RobolectricUtil.runAllBackgroundAndUi();

        watcher.assertExpected();
        assertTrue(fallbackCalled.get());
        assertNull(controller.getInstallListenerForTesting());
        assertFalse(InAppUpdatePolicy.isDiscoveryPromptAllowed());
    }

    private static class PendingAppUpdateInfoFixture {
        final AppUpdateManager mMockManager;
        final Task<AppUpdateInfo> mMockTask;
        final ArgumentCaptor<OnCompleteListener<AppUpdateInfo>> mCompleteCaptor;

        PendingAppUpdateInfoFixture(
                AppUpdateManager mockManager,
                Task<AppUpdateInfo> mockTask,
                ArgumentCaptor<OnCompleteListener<AppUpdateInfo>> completeCaptor) {
            mMockManager = mockManager;
            mMockTask = mockTask;
            mCompleteCaptor = completeCaptor;
        }
    }

    private PendingAppUpdateInfoFixture setupPendingAppUpdateInfoQuery() {
        AppUpdateManager mockManager = mock(AppUpdateManager.class);
        @SuppressWarnings("unchecked")
        Task<AppUpdateInfo> mockTask = mock(Task.class);
        @SuppressWarnings("unchecked")
        ArgumentCaptor<OnCompleteListener<AppUpdateInfo>> completeCaptor =
                ArgumentCaptor.forClass(OnCompleteListener.class);
        when(mockTask.addOnCompleteListener(completeCaptor.capture())).thenReturn(mockTask);
        when(mockTask.addOnSuccessListener(mUpdateInfoSuccessCaptor.capture()))
                .thenReturn(mockTask);
        when(mockTask.addOnFailureListener(any())).thenReturn(mockTask);
        when(mockManager.getAppUpdateInfo()).thenReturn(mockTask);
        InAppUpdateController.setAppUpdateManagerForTesting(mockManager);
        return new PendingAppUpdateInfoFixture(mockManager, mockTask, completeCaptor);
    }

    private void assertClearsDownloadedFlagWhenNotDownloaded(
            Consumer<InAppUpdateController> trigger) {
        int[] statuses = {
            InstallStatus.UNKNOWN, InstallStatus.DOWNLOADING, InstallStatus.PENDING,
        };
        for (int installStatus : statuses) {
            InAppUpdateController.resetResumeCooldownForTesting();
            InAppUpdatePolicy.setUpdateDownloaded(true);
            setMockManagerReporting(installStatus);

            InAppUpdateController controller = createController();
            trigger.accept(controller);
            RobolectricUtil.runAllBackgroundAndUi();
            assertFalse(
                    "Flag should be cleared for installStatus=" + installStatus,
                    InAppUpdatePolicy.isUpdateDownloaded());
        }
    }

    // =============================================================================================
    // Journey 1: Startup Check & Guard Conditions
    // =============================================================================================

    @Test
    @DisableFeatures(ChromeFeatureList.IN_APP_UPDATE_FLOW)
    public void testCheckAndStartUpdateFlow_featureDisabled_doesNothing() {
        setupUpdateDownloaded();

        InAppUpdateController controller = createController();
        controller.checkAndStartUpdateFlow();
        RobolectricUtil.runAllBackgroundAndUi();

        verify(mSnackbarManager, never()).showSnackbar(any());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.IN_APP_UPDATE_FLOW)
    public void testCheckAndStartUpdateFlow_updateAvailable_showsDiscoveryMessage() {
        setupUpdateAvailable();
        mFakeAppUpdateManager.setClientVersionStalenessDays(5);
        var watcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                InAppUpdateController.HISTOGRAM_DISCOVERY_STALENESS_DAYS, 5)
                        .expectIntRecord(
                                InAppUpdateController.HISTOGRAM_DISCOVERY_EVENT,
                                InAppUpdateDiscoveryEvent.PROMPTED)
                        .build();

        InAppUpdateController controller = createController();
        controller.checkAndStartUpdateFlow();
        RobolectricUtil.runAllBackgroundAndUi();

        watcher.assertExpected();
        verify(mMessageDispatcher)
                .enqueueWindowScopedMessage(mMessageModelCaptor.capture(), eq(false));
        PropertyModel model = mMessageModelCaptor.getValue();
        assertEquals(
                MessageIdentifier.IN_APP_UPDATE,
                model.get(MessageBannerProperties.MESSAGE_IDENTIFIER));
        assertEquals(
                mActivity.getString(R.string.in_app_update_discovery_title),
                model.get(MessageBannerProperties.TITLE));
        assertEquals(
                mActivity.getString(R.string.in_app_update_discovery_action),
                model.get(MessageBannerProperties.PRIMARY_BUTTON_TEXT));
        assertEquals(R.drawable.ic_chrome, model.get(MessageBannerProperties.ICON_RESOURCE_ID));
        // Enqueuing the message does not start the Play flow or the discovery backoff.
        assertNull(mFakeAppUpdateManager.getTypeForUpdateInProgress());
        assertNull(controller.getInstallListenerForTesting());
        assertTrue(InAppUpdatePolicy.isDiscoveryPromptAllowed());
        verify(mSnackbarManager, never()).showSnackbar(any());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.IN_APP_UPDATE_FLOW)
    public void testCheckAndStartUpdateFlow_nullMessageDispatcher_doesNotShowDiscoveryMessage() {
        setupUpdateAvailable();
        mFakeAppUpdateManager.setClientVersionStalenessDays(5);
        var watcher =
                HistogramWatcher.newBuilder()
                        .expectNoRecords(InAppUpdateController.HISTOGRAM_DISCOVERY_STALENESS_DAYS)
                        .expectNoRecords(InAppUpdateController.HISTOGRAM_DISCOVERY_EVENT)
                        .build();

        OneshotSupplierImpl<Boolean> promoShownSupplier = new OneshotSupplierImpl<>();
        promoShownSupplier.set(false);
        InAppUpdateController controller =
                new InAppUpdateController(
                        mActivity,
                        /* messageDispatcherSupplier= */ () -> null,
                        promoShownSupplier,
                        /* discoveryUiBlockerSupplier= */ () -> mDiscoveryUiSkipReason,
                        () -> mSnackbarManager);
        controller.checkAndStartUpdateFlow();
        RobolectricUtil.runAllBackgroundAndUi();

        watcher.assertExpected();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.IN_APP_UPDATE_FLOW)
    public void testCheckAndStartUpdateFlow_startupPromoShown_doesNotShowDiscoveryMessage() {
        setupUpdateAvailable();
        mStartupPromoShown = true;
        var watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        InAppUpdateController.HISTOGRAM_DISCOVERY_EVENT,
                        InAppUpdateDiscoveryEvent.SKIPPED_STARTUP_PROMO);

        InAppUpdateController controller = createController();
        controller.checkAndStartUpdateFlow();
        RobolectricUtil.runAllBackgroundAndUi();

        watcher.assertExpected();
        verify(mMessageDispatcher, never()).enqueueWindowScopedMessage(any(), anyBoolean());
        // Yielding to a promo is not a decline, so the message is offered the next time Chrome
        // starts.
        assertTrue(InAppUpdatePolicy.isDiscoveryPromptAllowed());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.IN_APP_UPDATE_FLOW)
    public void testCheckAndStartUpdateFlow_waitsForStartupPromoFlow() {
        setupUpdateAvailable();
        mStartupPromoShown = null;

        InAppUpdateController controller = createController();
        controller.checkAndStartUpdateFlow();
        RobolectricUtil.runAllBackgroundAndUi();
        verify(mMessageDispatcher, never()).enqueueWindowScopedMessage(any(), anyBoolean());

        mPromoShownSupplier.set(false);
        RobolectricUtil.runAllBackgroundAndUi();
        verify(mMessageDispatcher).enqueueWindowScopedMessage(any(), eq(false));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.IN_APP_UPDATE_FLOW)
    public void testCheckAndStartUpdateFlow_updateInProgress_doesNotShowDiscoveryMessage() {
        setupUpdateAvailable();
        mFakeAppUpdateManager.setClientVersionStalenessDays(5);
        mStartupPromoShown = null;
        var watcher =
                HistogramWatcher.newBuilder()
                        .expectNoRecords(InAppUpdateController.HISTOGRAM_DISCOVERY_STALENESS_DAYS)
                        .expectNoRecords(InAppUpdateController.HISTOGRAM_DISCOVERY_EVENT)
                        .build();

        InAppUpdateController controller = createController();
        controller.checkAndStartUpdateFlow();
        RobolectricUtil.runAllBackgroundAndUi();
        // The user starts the download from the app menu before the startup promo flow finishes.
        startFlexibleDownload(controller);
        mPromoShownSupplier.set(false);
        RobolectricUtil.runAllBackgroundAndUi();

        watcher.assertExpected();
        verify(mMessageDispatcher, never()).enqueueWindowScopedMessage(any(), anyBoolean());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.IN_APP_UPDATE_FLOW)
    public void testCheckAndStartUpdateFlow_discoveryThrottled_doesNotShowDiscoveryMessage() {
        setupUpdateAvailable();
        InAppUpdatePolicy.recordUpdateDeclined();
        var watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        InAppUpdateController.HISTOGRAM_DISCOVERY_EVENT,
                        InAppUpdateDiscoveryEvent.SKIPPED_BACKOFF);

        InAppUpdateController controller = createController();
        controller.checkAndStartUpdateFlow();
        RobolectricUtil.runAllBackgroundAndUi();

        watcher.assertExpected();
        verify(mMessageDispatcher, never()).enqueueWindowScopedMessage(any(), anyBoolean());
    }

    @Test
    @EnableFeatures(ENABLE_WITH_MIN_STALENESS_3_DAYS)
    public void testCheckAndStartUpdateFlow_belowStalenessThreshold_doesNotShowDiscoveryMessage() {
        setupUpdateAvailable();
        mFakeAppUpdateManager.setClientVersionStalenessDays(2);
        // The staleness is recorded for updates below the threshold too, so that the histogram
        // shows the whole distribution.
        var watcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                InAppUpdateController.HISTOGRAM_DISCOVERY_STALENESS_DAYS, 2)
                        .expectIntRecord(
                                InAppUpdateController.HISTOGRAM_DISCOVERY_EVENT,
                                InAppUpdateDiscoveryEvent.SKIPPED_BELOW_STALENESS_THRESHOLD)
                        .build();

        InAppUpdateController controller = createController();
        controller.checkAndStartUpdateFlow();
        RobolectricUtil.runAllBackgroundAndUi();

        watcher.assertExpected();
        verify(mMessageDispatcher, never()).enqueueWindowScopedMessage(any(), anyBoolean());
    }

    @Test
    @EnableFeatures(ENABLE_WITH_MIN_STALENESS_3_DAYS)
    public void testCheckAndStartUpdateFlow_stalenessUnknown_doesNotShowDiscoveryMessage() {
        setupUpdateAvailable();
        var watcher =
                HistogramWatcher.newBuilder()
                        .expectNoRecords(InAppUpdateController.HISTOGRAM_DISCOVERY_STALENESS_DAYS)
                        .expectIntRecord(
                                InAppUpdateController.HISTOGRAM_DISCOVERY_EVENT,
                                InAppUpdateDiscoveryEvent.SKIPPED_STALENESS_UNKNOWN)
                        .build();

        InAppUpdateController controller = createController();
        controller.checkAndStartUpdateFlow();
        RobolectricUtil.runAllBackgroundAndUi();

        watcher.assertExpected();
        verify(mMessageDispatcher, never()).enqueueWindowScopedMessage(any(), anyBoolean());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.IN_APP_UPDATE_FLOW)
    public void testCheckAndStartUpdateFlow_typeNotAllowed_doesNotShowDiscoveryMessage() {
        AppUpdateInfo mockInfo = mock(AppUpdateInfo.class);
        when(mockInfo.installStatus()).thenReturn(InstallStatus.UNKNOWN);
        when(mockInfo.updateAvailability()).thenReturn(UpdateAvailability.UPDATE_AVAILABLE);
        when(mockInfo.isUpdateTypeAllowed(any())).thenReturn(false);
        AppUpdateManager mockManager = mock(AppUpdateManager.class);
        when(mockManager.getAppUpdateInfo()).thenReturn(Tasks.forResult(mockInfo));
        InAppUpdateController.setAppUpdateManagerForTesting(mockManager);
        var watcher =
                HistogramWatcher.newBuilder()
                        .expectNoRecords(InAppUpdateController.HISTOGRAM_DISCOVERY_EVENT)
                        .build();

        InAppUpdateController controller = createController();
        controller.checkAndStartUpdateFlow();
        RobolectricUtil.runAllBackgroundAndUi();

        watcher.assertExpected();
        verify(mMessageDispatcher, never()).enqueueWindowScopedMessage(any(), anyBoolean());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.IN_APP_UPDATE_FLOW)
    public void testOnResume_updateAvailable_doesNotShowDiscoveryMessage() {
        // The message is offered once per startup, not each time Chrome returns to the
        // foreground.
        setupUpdateAvailable();

        InAppUpdateController controller = createController();
        controller.onResume();
        RobolectricUtil.runAllBackgroundAndUi();

        verify(mMessageDispatcher, never()).enqueueWindowScopedMessage(any(), anyBoolean());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.IN_APP_UPDATE_FLOW)
    public void testDiscoveryMessage_primaryAction_startsFlexibleFlow() {
        var watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        InAppUpdateController.HISTOGRAM_DOWNLOAD_RESULT,
                        InAppUpdateController.DownloadResult.FLOW_STARTED);

        InAppUpdateController controller = createController();
        PropertyModel model = showDiscoveryMessage(controller);
        tapDiscoveryMessageAction(model);
        RobolectricUtil.runAllBackgroundAndUi();

        watcher.assertExpected();
        assertEquals(
                Integer.valueOf(AppUpdateType.FLEXIBLE),
                mFakeAppUpdateManager.getTypeForUpdateInProgress());
        assertTrue(InAppUpdatePolicy.isDiscoveryPromptAllowed());
    }

    // The discovery message and the app menu item each query Play before starting the flow. While
    // one query is in flight, a tap on the other is ignored so that the flow is started once.

    @Test
    @EnableFeatures(ChromeFeatureList.IN_APP_UPDATE_FLOW)
    public void testDiscoveryMessage_primaryActionWhileMenuQueryPending_doesNotQueryAgain() {
        InAppUpdateController controller = createController();
        PropertyModel model = showDiscoveryMessage(controller);
        PendingAppUpdateInfoFixture fixture = setupPendingAppUpdateInfoQuery();

        controller.onMenuItemClicked(null);
        tapDiscoveryMessageAction(model);
        RobolectricUtil.runAllBackgroundAndUi();

        verify(fixture.mMockManager, times(1)).getAppUpdateInfo();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.IN_APP_UPDATE_FLOW)
    public void testOnMenuItemClicked_whileDiscoveryMessageQueryPending_doesNotQueryAgain() {
        InAppUpdateController controller = createController();
        PropertyModel model = showDiscoveryMessage(controller);
        PendingAppUpdateInfoFixture fixture = setupPendingAppUpdateInfoQuery();

        tapDiscoveryMessageAction(model);
        controller.onMenuItemClicked(null);
        RobolectricUtil.runAllBackgroundAndUi();

        verify(fixture.mMockManager, times(1)).getAppUpdateInfo();

        // Once the query completes, the app menu item responds to taps again.
        fixture.mCompleteCaptor.getValue().onComplete(fixture.mMockTask);
        controller.onMenuItemClicked(null);
        RobolectricUtil.runAllBackgroundAndUi();

        verify(fixture.mMockManager, times(2)).getAppUpdateInfo();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.IN_APP_UPDATE_FLOW)
    public void testDiscoveryMessage_primaryActionAfterDownloadStarted_doesNotStartFlowAgain() {
        var watcher =
                HistogramWatcher.newBuilder()
                        .expectNoRecords(InAppUpdateController.HISTOGRAM_DOWNLOAD_RESULT)
                        .build();

        InAppUpdateController controller = createController();
        PropertyModel model = showDiscoveryMessage(controller);
        // The download starts by another route while the message waits in the queue.
        setupUpdateDownloading();
        tapDiscoveryMessageAction(model);
        RobolectricUtil.runAllBackgroundAndUi();

        watcher.assertExpected();
        assertNotNull(controller.getInstallListenerForTesting());
        assertTrue(InAppUpdatePolicy.isDiscoveryPromptAllowed());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.IN_APP_UPDATE_FLOW)
    public void testDiscoveryMessage_visible_startsDiscoveryBackoff() {
        InAppUpdateController controller = createController();
        PropertyModel model = showDiscoveryMessage(controller);

        // A message that is still waiting in the queue, for example behind the tab switcher, does
        // not use up the backoff period.
        model.get(MessageBannerProperties.ON_FULLY_VISIBLE).onResult(false);
        assertTrue(InAppUpdatePolicy.isDiscoveryPromptAllowed());

        // Once the user could see it, the backoff starts whether or not they act on it.
        model.get(MessageBannerProperties.ON_FULLY_VISIBLE).onResult(true);
        assertFalse(InAppUpdatePolicy.isDiscoveryPromptAllowed());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.IN_APP_UPDATE_FLOW)
    public void testDestroy_leavesDiscoveryMessageToMessageFramework() {
        InAppUpdateController controller = createController();
        PropertyModel model = showDiscoveryMessage(controller);

        controller.destroy();
        // A tap that arrives after teardown is ignored.
        tapDiscoveryMessageAction(model);
        RobolectricUtil.runAllBackgroundAndUi();

        verify(mMessageDispatcher, never()).dismissMessage(any(), anyInt());
        assertNull(mFakeAppUpdateManager.getTypeForUpdateInProgress());
        assertTrue(InAppUpdatePolicy.isDiscoveryPromptAllowed());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.IN_APP_UPDATE_FLOW)
    @CommandLineFlags.Add({ChromeSwitches.DISABLE_STARTUP_PROMOS})
    public void testCheckAndStartUpdateFlow_messageMode_ignoresUiBlockerAndUnfocusedWindow() {
        setupUpdateAvailable();
        mFakeAppUpdateManager.setClientVersionStalenessDays(5);
        mActivityController.windowFocusChanged(false);
        mDiscoveryUiSkipReason = InAppUpdateDiscoveryEvent.SKIPPED_COMPETING_UI;
        var watcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                InAppUpdateController.HISTOGRAM_DISCOVERY_STALENESS_DAYS, 5)
                        .expectIntRecord(
                                InAppUpdateController.HISTOGRAM_DISCOVERY_EVENT,
                                InAppUpdateDiscoveryEvent.PROMPTED)
                        .build();

        createController().checkAndStartUpdateFlow();
        RobolectricUtil.runAllBackgroundAndUi();

        watcher.assertExpected();
        verify(mMessageDispatcher).enqueueWindowScopedMessage(any(), eq(false));
    }

    @Test
    @EnableFeatures(ENABLE_PLAY_DIALOG_DISCOVERY)
    public void testCheckAndStartUpdateFlow_playDialogMode_startsFlexibleFlowDirectly() {
        setupUpdateAvailable();
        mFakeAppUpdateManager.setClientVersionStalenessDays(5);

        var watcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                InAppUpdateController.HISTOGRAM_DISCOVERY_EVENT,
                                InAppUpdateDiscoveryEvent.PROMPTED)
                        .expectIntRecord(
                                InAppUpdateController.HISTOGRAM_DOWNLOAD_RESULT,
                                InAppUpdateController.DownloadResult.FLOW_STARTED)
                        .expectIntRecord(
                                InAppUpdateController.HISTOGRAM_DISCOVERY_STALENESS_DAYS, 5)
                        .build();

        InAppUpdateController controller = createController();
        controller.checkAndStartUpdateFlow();
        RobolectricUtil.runAllBackgroundAndUi();

        watcher.assertExpected();
        assertEquals(
                Integer.valueOf(AppUpdateType.FLEXIBLE),
                mFakeAppUpdateManager.getTypeForUpdateInProgress());
        assertNotNull(controller.getInstallListenerForTesting());
        assertNull(controller.getRestartSnackbarControllerForTesting());
        verify(mMessageDispatcher, never()).enqueueWindowScopedMessage(any(), anyBoolean());
        verify(mSnackbarManager, never()).showSnackbar(any());
        // Backoff starts as soon as Play's consent dialog is shown so repeated launches do not
        // re-prompt even if the user closes Chrome before returning a dialog result.
        assertFalse(InAppUpdatePolicy.isDiscoveryPromptAllowed());
    }

    @Test
    @EnableFeatures(ENABLE_PLAY_DIALOG_DISCOVERY)
    public void testCheckAndStartUpdateFlow_playDialogMode_nullMessageDispatcher_stillStartsFlow() {
        setupUpdateAvailable();
        mFakeAppUpdateManager.setClientVersionStalenessDays(5);

        var watcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                InAppUpdateController.HISTOGRAM_DISCOVERY_EVENT,
                                InAppUpdateDiscoveryEvent.PROMPTED)
                        .expectIntRecord(
                                InAppUpdateController.HISTOGRAM_DISCOVERY_STALENESS_DAYS, 5)
                        .build();

        OneshotSupplierImpl<Boolean> promoShownSupplier = new OneshotSupplierImpl<>();
        promoShownSupplier.set(false);
        InAppUpdateController controller =
                new InAppUpdateController(
                        mActivity,
                        () -> null,
                        promoShownSupplier,
                        () -> mDiscoveryUiSkipReason,
                        () -> mSnackbarManager);
        controller.checkAndStartUpdateFlow();
        RobolectricUtil.runAllBackgroundAndUi();

        watcher.assertExpected();
        assertEquals(
                Integer.valueOf(AppUpdateType.FLEXIBLE),
                mFakeAppUpdateManager.getTypeForUpdateInProgress());
    }

    @Test
    @EnableFeatures(ENABLE_PLAY_DIALOG_DISCOVERY)
    @CommandLineFlags.Add({ChromeSwitches.DISABLE_STARTUP_PROMOS})
    public void testCheckAndStartUpdateFlow_playDialogMode_startupPromosDisabled_exitsSilently() {
        setupUpdateAvailable();
        mFakeAppUpdateManager.setClientVersionStalenessDays(5);

        var watcher =
                HistogramWatcher.newBuilder()
                        .expectNoRecords(InAppUpdateController.HISTOGRAM_DISCOVERY_STALENESS_DAYS)
                        .expectNoRecords(InAppUpdateController.HISTOGRAM_DISCOVERY_EVENT)
                        .expectNoRecords(InAppUpdateController.HISTOGRAM_DOWNLOAD_RESULT)
                        .build();

        createController().checkAndStartUpdateFlow();
        RobolectricUtil.runAllBackgroundAndUi();

        watcher.assertExpected();
        assertNull(mFakeAppUpdateManager.getTypeForUpdateInProgress());
        assertTrue(InAppUpdatePolicy.isDiscoveryPromptAllowed());
    }

    @Test
    @EnableFeatures(ENABLE_PLAY_DIALOG_DISCOVERY)
    @CommandLineFlags.Add({
        ChromeSwitches.DISABLE_STARTUP_PROMOS,
        InAppUpdatePolicy.FORCE_IN_APP_UPDATE
    })
    public void
            testCheckAndStartUpdateFlow_playDialogMode_startupPromosDisabled_honoredWithForceUpdate() {
        setupUpdateAvailable();
        mFakeAppUpdateManager.setClientVersionStalenessDays(5);

        var watcher =
                HistogramWatcher.newBuilder()
                        .expectNoRecords(InAppUpdateController.HISTOGRAM_DISCOVERY_STALENESS_DAYS)
                        .expectNoRecords(InAppUpdateController.HISTOGRAM_DISCOVERY_EVENT)
                        .expectNoRecords(InAppUpdateController.HISTOGRAM_DOWNLOAD_RESULT)
                        .build();

        createController().checkAndStartUpdateFlow();
        RobolectricUtil.runAllBackgroundAndUi();

        watcher.assertExpected();
        assertNull(mFakeAppUpdateManager.getTypeForUpdateInProgress());
        assertTrue(InAppUpdatePolicy.isDiscoveryPromptAllowed());
    }

    private void assertPlayDialogSkip(@InAppUpdateDiscoveryEvent int expectedEvent) {
        var watcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                InAppUpdateController.HISTOGRAM_DISCOVERY_EVENT, expectedEvent)
                        .expectNoRecords(InAppUpdateController.HISTOGRAM_DOWNLOAD_RESULT)
                        .build();

        createController().checkAndStartUpdateFlow();
        RobolectricUtil.runAllBackgroundAndUi();

        watcher.assertExpected();
        assertNull(mFakeAppUpdateManager.getTypeForUpdateInProgress());
        assertTrue(InAppUpdatePolicy.isDiscoveryPromptAllowed());
    }

    @Test
    @EnableFeatures(ENABLE_PLAY_DIALOG_DISCOVERY)
    public void testCheckAndStartUpdateFlow_playDialogMode_attemptedAtMostOncePerActivity() {
        setupUpdateAvailable();

        InAppUpdateController controller = createController();
        controller.checkAndStartUpdateFlow();
        RobolectricUtil.runAllBackgroundAndUi();
        assertNotNull(controller.getInstallListenerForTesting());

        // Simulate the user canceling and clearing backoff; a second startup check on the same
        // controller instance must still not re-offer discovery in this activity.
        controller.handleActivityResult(
                InAppUpdateController.REQUEST_CODE_IN_APP_UPDATE, Activity.RESULT_CANCELED);
        InAppUpdatePolicy.resetForTesting();
        InAppUpdatePolicy.setIsOfficialBuildForTesting(true);
        setupUpdateAvailable();

        var watcher =
                HistogramWatcher.newBuilder()
                        .expectNoRecords(InAppUpdateController.HISTOGRAM_DISCOVERY_EVENT)
                        .expectNoRecords(InAppUpdateController.HISTOGRAM_DISCOVERY_STALENESS_DAYS)
                        .expectNoRecords(InAppUpdateController.HISTOGRAM_DOWNLOAD_RESULT)
                        .build();

        controller.checkAndStartUpdateFlow();
        RobolectricUtil.runAllBackgroundAndUi();

        watcher.assertExpected();
    }

    @Test
    @EnableFeatures(ENABLE_PLAY_DIALOG_DISCOVERY)
    public void testCheckAndStartUpdateFlow_playDialogMode_foregroundFocusAndUiBlockerPrecedence() {
        setupUpdateAvailable();

        // Paused activity skips as NOT_IN_FOREGROUND even before checking Chrome UI blockers.
        ApplicationStatus.onStateChangeForTesting(mActivity, ActivityState.PAUSED);
        assertPlayDialogSkip(InAppUpdateDiscoveryEvent.SKIPPED_NOT_IN_FOREGROUND);

        mDiscoveryUiSkipReason = InAppUpdateDiscoveryEvent.SKIPPED_COMPETING_UI;
        assertPlayDialogSkip(InAppUpdateDiscoveryEvent.SKIPPED_NOT_IN_FOREGROUND);

        // Resumed but unfocused without a Chrome UI blocker (e.g. unfocused multi-window or system
        // popup) skips as NOT_IN_FOREGROUND.
        ApplicationStatus.onStateChangeForTesting(mActivity, ActivityState.RESUMED);
        mActivityController.windowFocusChanged(false);
        mDiscoveryUiSkipReason = null;
        assertPlayDialogSkip(InAppUpdateDiscoveryEvent.SKIPPED_NOT_IN_FOREGROUND);

        // Resumed and unfocused with an active Chrome UI blocker (e.g. ComponentDialog taking
        // window focus) still attributes the skip to the UI blocker.
        mDiscoveryUiSkipReason = InAppUpdateDiscoveryEvent.SKIPPED_COMPETING_UI;
        assertPlayDialogSkip(InAppUpdateDiscoveryEvent.SKIPPED_COMPETING_UI);
    }

    @Test
    @EnableFeatures(ENABLE_PLAY_DIALOG_DISCOVERY)
    public void testCheckAndStartUpdateFlow_playDialogMode_startFlowFails_recordsStartFlowFailed()
            throws Exception {
        setupUpdateAvailable();
        mFakeAppUpdateManager.setClientVersionStalenessDays(5);
        AppUpdateInfo info = mFakeAppUpdateManager.getAppUpdateInfo().getResult();
        AppUpdateManager mockManager = mock(AppUpdateManager.class);
        when(mockManager.getAppUpdateInfo()).thenReturn(Tasks.forResult(info));
        when(mockManager.startUpdateFlowForResult(any(), any(Activity.class), any(), anyInt()))
                .thenReturn(false);
        InAppUpdateController.setAppUpdateManagerForTesting(mockManager);

        var watcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                InAppUpdateController.HISTOGRAM_DOWNLOAD_RESULT,
                                InAppUpdateController.DownloadResult.START_FAILED)
                        .expectIntRecord(
                                InAppUpdateController.HISTOGRAM_DISCOVERY_STALENESS_DAYS, 5)
                        .expectIntRecord(
                                InAppUpdateController.HISTOGRAM_DISCOVERY_EVENT,
                                InAppUpdateDiscoveryEvent.START_FLOW_FAILED)
                        .build();

        InAppUpdateController controller = createController();
        controller.checkAndStartUpdateFlow();
        RobolectricUtil.runAllBackgroundAndUi();

        watcher.assertExpected();
        assertNull(controller.getInstallListenerForTesting());
        assertFalse(InAppUpdatePolicy.isDiscoveryPromptAllowed());
    }

    @Test
    @EnableFeatures(ENABLE_PLAY_DIALOG_DISCOVERY)
    @CommandLineFlags.Add({ChromeSwitches.DISABLE_STARTUP_PROMOS})
    public void testOnMenuItemClicked_playDialogMode_bypassesDiscoveryGuardsAndPromoShown() {
        setupUpdateAvailable();
        InAppUpdatePolicy.recordDiscoveryPromptShown();
        mStartupPromoShown = true;
        mDiscoveryUiSkipReason = InAppUpdateDiscoveryEvent.SKIPPED_COMPETING_UI;

        var watcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                InAppUpdateController.HISTOGRAM_APP_MENU_ACTION,
                                InAppUpdateController.AppMenuAction.TRIGGER_DOWNLOAD)
                        .expectNoRecords(InAppUpdateController.HISTOGRAM_DISCOVERY_EVENT)
                        .build();

        createController().onMenuItemClicked(null);
        RobolectricUtil.runAllBackgroundAndUi();

        watcher.assertExpected();
        assertEquals(
                Integer.valueOf(AppUpdateType.FLEXIBLE),
                mFakeAppUpdateManager.getTypeForUpdateInProgress());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.IN_APP_UPDATE_FLOW)
    public void testCheckAndStartUpdateFlow_cannotShowSnackbar_doesNothing() {
        when(mSnackbarManager.canShowSnackbar()).thenReturn(false);
        setupUpdateDownloaded();

        var watcher =
                HistogramWatcher.newBuilder()
                        .expectNoRecords(
                                InAppUpdateSnackbarController.HISTOGRAM_RESTART_SNACKBAR_EVENT)
                        .build();

        InAppUpdateController controller = createController();
        controller.checkAndStartUpdateFlow();
        RobolectricUtil.runAllBackgroundAndUi();

        watcher.assertExpected();
        verify(mSnackbarManager, never()).showSnackbar(any());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.IN_APP_UPDATE_FLOW)
    public void testCheckAndStartUpdateFlow_nullSnackbarManager_doesNothing() {
        setupUpdateDownloaded();

        InAppUpdateController controller =
                new InAppUpdateController(
                        mActivity,
                        () -> mMessageDispatcher,
                        new OneshotSupplierImpl<>(),
                        /* discoveryUiBlockerSupplier= */ () -> mDiscoveryUiSkipReason,
                        /* snackbarManagerSupplier= */ () -> null);
        controller.checkAndStartUpdateFlow();
        RobolectricUtil.runAllBackgroundAndUi();

        verify(mSnackbarManager, never()).showSnackbar(any());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.IN_APP_UPDATE_FLOW)
    public void testCheckAndStartUpdateFlow_activityDestroyed_doesNothing() {
        setupUpdateDownloaded();
        mActivityController.destroy();

        InAppUpdateController controller = createController();
        controller.checkAndStartUpdateFlow();
        RobolectricUtil.runAllBackgroundAndUi();

        verify(mSnackbarManager, never()).showSnackbar(any());
    }

    // The staleness threshold does not gate the restart prompt or the user-initiated app menu path.
    // Threshold rules, including the unknown-staleness case, are covered in InAppUpdatePolicyTest.

    @Test
    @EnableFeatures(ENABLE_WITH_MIN_STALENESS_3_DAYS)
    public void
            testCheckAndStartUpdateFlow_downloadedBelowStalenessThreshold_showsRestartSnackbar() {
        // An update that is already downloaded should always be offered for relaunch.
        setupUpdateDownloaded();
        mFakeAppUpdateManager.setClientVersionStalenessDays(0);

        InAppUpdateController controller = createController();
        controller.checkAndStartUpdateFlow();
        RobolectricUtil.runAllBackgroundAndUi();

        verify(mMockRestartScheduler).start();
        verify(mSnackbarManager).showSnackbar(mSnackbarCaptor.capture());
        assertEquals(
                Snackbar.UMA_IN_APP_UPDATE_RESTART,
                mSnackbarCaptor.getValue().getIdentifierForTesting());
    }

    @Test
    @EnableFeatures(ENABLE_WITH_MIN_STALENESS_3_DAYS)
    public void testOnMenuItemClicked_belowStalenessThreshold_startsFlexibleFlow() {
        // The user asked for the update explicitly, so the threshold does not apply.
        setupUpdateAvailable();
        mFakeAppUpdateManager.setClientVersionStalenessDays(0);

        var watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        InAppUpdateController.HISTOGRAM_APP_MENU_ACTION,
                        InAppUpdateController.AppMenuAction.TRIGGER_DOWNLOAD);

        InAppUpdateController controller = createController();
        controller.onMenuItemClicked(null);
        RobolectricUtil.runAllBackgroundAndUi();

        watcher.assertExpected();
        assertEquals(
                Integer.valueOf(AppUpdateType.FLEXIBLE),
                mFakeAppUpdateManager.getTypeForUpdateInProgress());
    }

    // =============================================================================================
    // Journey 2: Background Download Progress & Results
    // =============================================================================================

    @Test
    @EnableFeatures(ChromeFeatureList.IN_APP_UPDATE_FLOW)
    public void testInstallListener_downloadSucceeded() {
        // Seed a restart backoff before starting to verify it gets cleared upon download
        // completion.
        InAppUpdatePolicy.recordRestartDeclined();
        assertFalse(InAppUpdatePolicy.isRestartPromptAllowed());

        var watcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                InAppUpdateController.HISTOGRAM_DOWNLOAD_RESULT,
                                InAppUpdateController.DownloadResult.FLOW_STARTED)
                        .expectIntRecord(
                                InAppUpdateController.HISTOGRAM_DOWNLOAD_RESULT,
                                InAppUpdateController.DownloadResult.SUCCEEDED)
                        .build();

        InAppUpdateController controller = createController();
        startFlexibleDownload(controller);
        mFakeAppUpdateManager.downloadCompletes();
        RobolectricUtil.runAllBackgroundAndUi();

        watcher.assertExpected();
        assertNull(controller.getInstallListenerForTesting());
        verify(mMockRestartScheduler).start();

        // Verify restart backoff is cleared and restart snackbar is displayed.
        assertTrue(InAppUpdatePolicy.isRestartPromptAllowed());
        verify(mSnackbarManager).showSnackbar(mSnackbarCaptor.capture());
        assertEquals(
                Snackbar.UMA_IN_APP_UPDATE_RESTART,
                mSnackbarCaptor.getValue().getIdentifierForTesting());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.IN_APP_UPDATE_FLOW)
    public void testInstallListener_downloadFails() {
        var watcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                InAppUpdateController.HISTOGRAM_DOWNLOAD_RESULT,
                                InAppUpdateController.DownloadResult.FLOW_STARTED)
                        .expectIntRecord(
                                InAppUpdateController.HISTOGRAM_DOWNLOAD_RESULT,
                                InAppUpdateController.DownloadResult.DOWNLOAD_FAILED)
                        .build();

        InAppUpdateController controller = createController();
        startFlexibleDownload(controller);
        InAppUpdatePolicy.setUpdateDownloaded(true);
        mFakeAppUpdateManager.downloadFails();
        RobolectricUtil.runAllBackgroundAndUi();

        watcher.assertExpected();
        assertNull(controller.getInstallListenerForTesting());
        assertFalse(InAppUpdatePolicy.isDiscoveryPromptAllowed());
        assertFalse(InAppUpdatePolicy.isUpdateDownloaded());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.IN_APP_UPDATE_FLOW)
    public void testInstallListener_downloadCanceled() {
        var watcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                InAppUpdateController.HISTOGRAM_DOWNLOAD_RESULT,
                                InAppUpdateController.DownloadResult.FLOW_STARTED)
                        .expectIntRecord(
                                InAppUpdateController.HISTOGRAM_DOWNLOAD_RESULT,
                                InAppUpdateController.DownloadResult.DOWNLOAD_CANCELED)
                        .build();

        InAppUpdateController controller = createController();
        startFlexibleDownload(controller);
        InAppUpdatePolicy.setUpdateDownloaded(true);
        mFakeAppUpdateManager.userCancelsDownload();
        RobolectricUtil.runAllBackgroundAndUi();

        watcher.assertExpected();
        assertNull(controller.getInstallListenerForTesting());
        assertFalse(InAppUpdatePolicy.isDiscoveryPromptAllowed());
        assertFalse(InAppUpdatePolicy.isUpdateDownloaded());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.IN_APP_UPDATE_FLOW)
    public void testInstallListener_activityFinishing_ignoresUpdate() {
        setupUpdateAvailable();

        InAppUpdateController controller = createController();
        controller.onMenuItemClicked(null);
        RobolectricUtil.runAllBackgroundAndUi();

        assertNotNull(controller.getInstallListenerForTesting());

        mActivity.finish();

        mFakeAppUpdateManager.userAcceptsUpdate();
        mFakeAppUpdateManager.downloadStarts();
        mFakeAppUpdateManager.downloadCompletes();
        RobolectricUtil.runAllBackgroundAndUi();

        verify(mSnackbarManager, never()).showSnackbar(any());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.IN_APP_UPDATE_FLOW)
    public void testHandleActivityResult_canceled() {
        setupUpdateAvailable();

        InAppUpdateController controller = createController();
        controller.onMenuItemClicked(null);
        RobolectricUtil.runAllBackgroundAndUi();

        assertNotNull(controller.getInstallListenerForTesting());
        assertTrue(InAppUpdatePolicy.isDiscoveryPromptAllowed());
        assertTrue(InAppUpdatePolicy.isEligible());

        // Calling handleActivityResult with an unrecognized request code is a safe no-op.
        controller.handleActivityResult(99999, Activity.RESULT_OK);
        assertNotNull(controller.getInstallListenerForTesting());

        var watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        InAppUpdateController.HISTOGRAM_DOWNLOAD_RESULT,
                        InAppUpdateController.DownloadResult.PROMPT_CANCELED);

        // Record a user cancellation result.
        controller.handleActivityResult(
                InAppUpdateController.REQUEST_CODE_IN_APP_UPDATE, Activity.RESULT_CANCELED);

        watcher.assertExpected();

        // Active listener is cleaned up on cancellation.
        assertNull(controller.getInstallListenerForTesting());
        // Automated discovery prompt is now throttled.
        assertFalse(InAppUpdatePolicy.isDiscoveryPromptAllowed());
        // But general eligibility remains true (so manual menu clicks work).
        assertTrue(InAppUpdatePolicy.isEligible());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.IN_APP_UPDATE_FLOW)
    public void testHandleActivityResult_failureRecordsMetricAndBackoff() {
        setupUpdateAvailable();

        InAppUpdateController controller = createController();
        controller.onMenuItemClicked(null);
        RobolectricUtil.runAllBackgroundAndUi();

        assertNotNull(controller.getInstallListenerForTesting());
        assertTrue(InAppUpdatePolicy.isDiscoveryPromptAllowed());

        var watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        InAppUpdateController.HISTOGRAM_DOWNLOAD_RESULT,
                        InAppUpdateController.DownloadResult.PLAY_CORE_FAILED);

        controller.handleActivityResult(
                InAppUpdateController.REQUEST_CODE_IN_APP_UPDATE,
                ActivityResult.RESULT_IN_APP_UPDATE_FAILED);

        watcher.assertExpected();
        assertNull(controller.getInstallListenerForTesting());
        assertFalse(InAppUpdatePolicy.isDiscoveryPromptAllowed());
    }

    // =============================================================================================
    // Journey 3: Restart Prompt & App Relaunch
    // =============================================================================================

    @Test
    @DisableFeatures(ChromeFeatureList.IN_APP_UPDATE_FLOW)
    public void testOnResume_featureDisabled_doesNothing() {
        setupUpdateDownloaded();

        InAppUpdateController controller = createController();
        controller.onResume();
        RobolectricUtil.runAllBackgroundAndUi();

        verify(mSnackbarManager, never()).showSnackbar(any());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.IN_APP_UPDATE_FLOW)
    public void testOnResume_downloadedShowsRestartSnackbar() {
        setupUpdateDownloaded();

        var watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        InAppUpdateSnackbarController.HISTOGRAM_RESTART_SNACKBAR_EVENT,
                        InAppUpdateSnackbarEvent.IMPRESSION);

        InAppUpdateController controller = createController();
        controller.onResume();
        RobolectricUtil.runAllBackgroundAndUi();

        watcher.assertExpected();
        verify(mMockRestartScheduler).start();

        verify(mSnackbarManager).showSnackbar(mSnackbarCaptor.capture());
        Snackbar snackbar = mSnackbarCaptor.getValue();
        assertEquals(
                mActivity.getString(R.string.in_app_update_restart_title),
                snackbar.getTextForTesting());
        assertEquals(
                mActivity.getString(R.string.in_app_update_restart_action),
                snackbar.getActionText());
        assertEquals(Snackbar.UMA_IN_APP_UPDATE_RESTART, snackbar.getIdentifierForTesting());
        assertEquals(SnackbarManager.DEFAULT_SNACKBAR_DURATION_LONG_MS, snackbar.getDuration());
        assertTrue(InAppUpdatePolicy.isEligible());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.IN_APP_UPDATE_FLOW)
    public void
            testCheckAndStartUpdateFlow_downloadedWithDiscoveryBackoffActive_showsRestartSnackbar() {
        setupUpdateDownloaded();

        // Record discovery prompt declined, activating 24h discovery backoff.
        InAppUpdatePolicy.recordUpdateDeclined();
        assertFalse(InAppUpdatePolicy.isDiscoveryPromptAllowed());
        assertTrue(InAppUpdatePolicy.isRestartPromptAllowed());

        var watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        InAppUpdateSnackbarController.HISTOGRAM_RESTART_SNACKBAR_EVENT,
                        InAppUpdateSnackbarEvent.IMPRESSION);

        InAppUpdateController controller = createController();
        controller.checkAndStartUpdateFlow();
        RobolectricUtil.runAllBackgroundAndUi();

        watcher.assertExpected();

        // Even though discovery backoff is active, the restart snackbar MUST still be shown.
        verify(mSnackbarManager).showSnackbar(mSnackbarCaptor.capture());
        assertEquals(
                Snackbar.UMA_IN_APP_UPDATE_RESTART,
                mSnackbarCaptor.getValue().getIdentifierForTesting());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.IN_APP_UPDATE_FLOW)
    public void testOnResume_downloadingRegistersListenerAndCompletes() {
        setupUpdateDownloading();

        InAppUpdateController controller = createController();
        assertNull(controller.getInstallListenerForTesting());

        controller.onResume();
        RobolectricUtil.runAllBackgroundAndUi();

        // Listener is registered because update is DOWNLOADING.
        assertNotNull(controller.getInstallListenerForTesting());

        // When download completes, listener displays restart snackbar.
        mFakeAppUpdateManager.downloadCompletes();
        RobolectricUtil.runAllBackgroundAndUi();

        assertNull(controller.getInstallListenerForTesting());
        verify(mSnackbarManager).showSnackbar(mSnackbarCaptor.capture());
        assertEquals(
                Snackbar.UMA_IN_APP_UPDATE_RESTART,
                mSnackbarCaptor.getValue().getIdentifierForTesting());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.IN_APP_UPDATE_FLOW)
    public void testOnResume_tapRestartAction_completesUpdate() {
        setupUpdateDownloaded();

        InAppUpdateController controller = createController();
        controller.onResume();
        RobolectricUtil.runAllBackgroundAndUi();
        assertTrue(InAppUpdatePolicy.isUpdateDownloaded());

        verify(mSnackbarManager).showSnackbar(mSnackbarCaptor.capture());
        Snackbar snackbar = mSnackbarCaptor.getValue();

        var watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        InAppUpdateSnackbarController.HISTOGRAM_RESTART_SNACKBAR_EVENT,
                        InAppUpdateSnackbarEvent.ACTION_TAPPED);

        snackbar.getController().onAction(null);
        RobolectricUtil.runAllBackgroundAndUi();
        assertFalse(InAppUpdatePolicy.isUpdateDownloaded());

        watcher.assertExpected();
        assertTrue(mFakeAppUpdateManager.isInstallSplashScreenVisible());
    }

    // =============================================================================================
    // Journey 4: Dismissals & Backoff Policies
    // =============================================================================================

    @Test
    @EnableFeatures(ChromeFeatureList.IN_APP_UPDATE_FLOW)
    public void testShowRestartSnackbar_dismissNoAction_recordsBackoff() {
        setupUpdateDownloaded();

        InAppUpdateController controller = createController();
        controller.onResume();
        RobolectricUtil.runAllBackgroundAndUi();

        verify(mSnackbarManager).showSnackbar(mSnackbarCaptor.capture());
        Snackbar snackbar = mSnackbarCaptor.getValue();

        var watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        InAppUpdateSnackbarController.HISTOGRAM_RESTART_SNACKBAR_EVENT,
                        InAppUpdateSnackbarEvent.DISMISSED_NO_ACTION);

        // User allows restart snackbar to time out passively without action.
        snackbar.getController().onDismissNoAction(null);
        watcher.assertExpected();

        // Passive timeout records restart backoff in InAppUpdatePolicy.
        assertFalse(InAppUpdatePolicy.isRestartPromptAllowed());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.IN_APP_UPDATE_FLOW)
    public void testLifecycleInterruption_recordsLifecycleEventAndSkipsBackoff() {
        setupUpdateDownloaded();

        InAppUpdateController controller = createController();
        controller.onResume();
        RobolectricUtil.runAllBackgroundAndUi();

        verify(mSnackbarManager).showSnackbar(mSnackbarCaptor.capture());
        Snackbar snackbar = mSnackbarCaptor.getValue();

        // Activity transitions to STOPPED (e.g. app backgrounded or screen rotated).
        ApplicationStatus.onStateChangeForTesting(mActivity, ActivityState.STOPPED);

        var watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        InAppUpdateSnackbarController.HISTOGRAM_RESTART_SNACKBAR_EVENT,
                        InAppUpdateSnackbarEvent.DISMISSED_BY_LIFECYCLE);

        snackbar.getController().onDismissNoAction(null);
        watcher.assertExpected();

        // Lifecycle dismissal must NOT record restart backoff.
        assertTrue(InAppUpdatePolicy.isRestartPromptAllowed());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.IN_APP_UPDATE_FLOW)
    public void testConfigurationChange_recordsLifecycleEventAndSkipsBackoff() {
        withConfigurationChangingActivity(
                activity -> {
                    setupUpdateDownloaded();

                    InAppUpdateController controller = createController(activity);
                    controller.onResume();
                    RobolectricUtil.runAllBackgroundAndUi();

                    verify(mSnackbarManager).showSnackbar(mSnackbarCaptor.capture());
                    Snackbar snackbar = mSnackbarCaptor.getValue();

                    // Activity is undergoing a configuration change (e.g. screen rotation).
                    activity.setIsChangingConfigurations(true);

                    var watcher =
                            HistogramWatcher.newSingleRecordWatcher(
                                    InAppUpdateSnackbarController.HISTOGRAM_RESTART_SNACKBAR_EVENT,
                                    InAppUpdateSnackbarEvent.DISMISSED_BY_LIFECYCLE);

                    snackbar.getController().onDismissNoAction(null);
                    watcher.assertExpected();

                    // Configuration change dismissal must NOT record restart backoff.
                    assertTrue(InAppUpdatePolicy.isRestartPromptAllowed());
                });
    }

    // =============================================================================================
    // Journey 5: Activity Teardown & Lifecycle Guards
    // =============================================================================================

    @Test
    @EnableFeatures(ChromeFeatureList.IN_APP_UPDATE_FLOW)
    public void testDestroy_dismissesRestartSnackbarAndResetsState() {
        setupUpdateDownloaded();

        // Teardown dismissal suppresses dismissal telemetry; only the two IMPRESSIONs are recorded.
        var watcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecords(
                                InAppUpdateSnackbarController.HISTOGRAM_RESTART_SNACKBAR_EVENT,
                                InAppUpdateSnackbarEvent.IMPRESSION,
                                InAppUpdateSnackbarEvent.IMPRESSION)
                        .build();

        InAppUpdateController controller = createController();
        controller.onResume();
        RobolectricUtil.runAllBackgroundAndUi();

        verify(mSnackbarManager).showSnackbar(mSnackbarCaptor.capture());
        Snackbar snackbar = mSnackbarCaptor.getValue();

        controller.destroy();
        verify(mSnackbarManager).dismissSnackbars(any());

        // Simulate SnackbarManager notifying controller of dismissal during teardown.
        snackbar.getController().onDismissNoAction(/* actionData= */ null);

        // Teardown dismissal suppresses restart decline backoff and telemetry.
        assertTrue(InAppUpdatePolicy.isRestartPromptAllowed());

        // Verify that after destroy(), resuming another controller can show restart snackbar again.
        InAppUpdateController.resetResumeCooldownForTesting();
        InAppUpdateController newController = createController();
        newController.onResume();
        RobolectricUtil.runAllBackgroundAndUi();

        // Second showSnackbar call succeeds because state was reset.
        verify(mSnackbarManager, times(2)).showSnackbar(any());
        watcher.assertExpected();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.IN_APP_UPDATE_FLOW)
    public void testDestroy_unregistersListener() {
        setupUpdateAvailable();

        InAppUpdateController controller = createController();
        controller.onMenuItemClicked(null);
        RobolectricUtil.runAllBackgroundAndUi();

        assertNotNull(controller.getInstallListenerForTesting());

        controller.destroy();
        assertNull(controller.getInstallListenerForTesting());

        // Repeated teardown is idempotent and safe.
        controller.destroy();
        assertNull(controller.getInstallListenerForTesting());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.IN_APP_UPDATE_FLOW)
    public void testDestroy_suppressesLateActionTap() {
        setupUpdateDownloaded();

        InAppUpdateController controller = createController();
        controller.onResume();
        RobolectricUtil.runAllBackgroundAndUi();

        verify(mSnackbarManager).showSnackbar(mSnackbarCaptor.capture());
        Snackbar snackbar = mSnackbarCaptor.getValue();

        var watcher =
                HistogramWatcher.newBuilder()
                        .expectNoRecords(
                                InAppUpdateSnackbarController.HISTOGRAM_RESTART_SNACKBAR_EVENT)
                        .build();

        controller.destroy();
        snackbar.getController().onAction(null);
        RobolectricUtil.runAllBackgroundAndUi();

        watcher.assertExpected();
        assertFalse(mFakeAppUpdateManager.isInstallSplashScreenVisible());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.IN_APP_UPDATE_FLOW)
    public void testOnMenuItemClicked_downloadAcceptedStartsFlexibleFlow() {
        setupUpdateAvailable();

        var watcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                InAppUpdateController.HISTOGRAM_APP_MENU_ACTION,
                                InAppUpdateController.AppMenuAction.TRIGGER_DOWNLOAD)
                        .expectIntRecord(
                                InAppUpdateController.HISTOGRAM_DOWNLOAD_RESULT,
                                InAppUpdateController.DownloadResult.FLOW_STARTED)
                        .build();

        InAppUpdateController controller = createController();
        controller.onMenuItemClicked(null);
        RobolectricUtil.runAllBackgroundAndUi();

        watcher.assertExpected();
        assertEquals(
                Integer.valueOf(AppUpdateType.FLEXIBLE),
                mFakeAppUpdateManager.getTypeForUpdateInProgress());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.IN_APP_UPDATE_FLOW)
    public void testCheckAndStartUpdateFlow_activityFinishing_doesNothing() {
        mActivity.finish();
        setupUpdateDownloaded();

        InAppUpdateController controller = createController();
        controller.checkAndStartUpdateFlow();
        RobolectricUtil.runAllBackgroundAndUi();

        verify(mSnackbarManager, never()).showSnackbar(any());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.IN_APP_UPDATE_FLOW)
    public void testOnMenuItemClicked_downloadedCompletesUpdate() {
        setupUpdateDownloaded();

        var watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        InAppUpdateController.HISTOGRAM_APP_MENU_ACTION,
                        InAppUpdateController.AppMenuAction.TRIGGER_RESTART);

        InAppUpdatePolicy.setUpdateDownloaded(true);
        InAppUpdateController controller = createController();
        controller.onMenuItemClicked(null);
        RobolectricUtil.runAllBackgroundAndUi();
        assertFalse(InAppUpdatePolicy.isUpdateDownloaded());

        watcher.assertExpected();
        assertTrue(mFakeAppUpdateManager.isInstallSplashScreenVisible());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.IN_APP_UPDATE_FLOW)
    public void testOnResume_activityFinishing_doesNothing() {
        mActivity.finish();
        setupUpdateDownloaded();

        InAppUpdateController controller = createController();
        controller.onResume();
        RobolectricUtil.runAllBackgroundAndUi();

        verify(mSnackbarManager, never()).showSnackbar(any());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.IN_APP_UPDATE_FLOW)
    public void testOnMenuItemClicked_downloading_registersListener() {
        setupUpdateDownloading();

        var watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        InAppUpdateController.HISTOGRAM_APP_MENU_ACTION,
                        InAppUpdateController.AppMenuAction.ALREADY_DOWNLOADING);

        InAppUpdateController controller = createController();
        controller.onMenuItemClicked(null);
        RobolectricUtil.runAllBackgroundAndUi();

        watcher.assertExpected();
        assertNotNull(controller.getInstallListenerForTesting());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.IN_APP_UPDATE_FLOW)
    public void testOnMenuItemClicked_duplicateTapWhileFlowStarting_debounced() {
        PendingAppUpdateInfoFixture fixture = setupPendingAppUpdateInfoQuery();

        InAppUpdateController controller = createController();

        // First click begins flow and sets mIsFlowStarting = true.
        controller.onMenuItemClicked(null);

        // Second click while first is pending should be debounced without querying manager again.
        controller.onMenuItemClicked(null);
        RobolectricUtil.runAllBackgroundAndUi();

        verify(fixture.mMockManager, times(1)).getAppUpdateInfo();

        // Resolve the pending task and verify mIsFlowStarting resets so subsequent clicks proceed.
        AppUpdateInfo mockInfo = mock(AppUpdateInfo.class);
        when(mockInfo.installStatus()).thenReturn(InstallStatus.UNKNOWN);
        when(mockInfo.updateAvailability()).thenReturn(UpdateAvailability.UPDATE_NOT_AVAILABLE);
        fixture.mCompleteCaptor.getValue().onComplete(fixture.mMockTask);
        mUpdateInfoSuccessCaptor.getValue().onSuccess(mockInfo);
        RobolectricUtil.runAllBackgroundAndUi();

        controller.onMenuItemClicked(null);
        RobolectricUtil.runAllBackgroundAndUi();

        verify(fixture.mMockManager, times(2)).getAppUpdateInfo();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.IN_APP_UPDATE_FLOW)
    public void testOnMenuItemClicked_activityStoppedWhilePending_resetsFlowStartingOnCompletion() {
        PendingAppUpdateInfoFixture fixture = setupPendingAppUpdateInfoQuery();

        InAppUpdateController controller = createController();

        // First click begins flow and sets mIsFlowStarting = true.
        controller.onMenuItemClicked(null);
        RobolectricUtil.runAllBackgroundAndUi();
        verify(fixture.mMockManager, times(1)).getAppUpdateInfo();

        // While task is pending, Activity is stopped (user backgrounds Chrome).
        mActivityController.pause().stop();

        // Second click while activity is stopped or pending is debounced.
        controller.onMenuItemClicked(null);
        RobolectricUtil.runAllBackgroundAndUi();
        verify(fixture.mMockManager, times(1)).getAppUpdateInfo();

        // Task completes in the background (invoking the unscoped OnCompleteListener).
        fixture.mCompleteCaptor.getValue().onComplete(fixture.mMockTask);
        RobolectricUtil.runAllBackgroundAndUi();

        // Activity is resumed.
        mActivityController.restart().start().resume();

        // Second click after task completion should now proceed rather than being permanently
        // debounced.
        controller.onMenuItemClicked(null);
        RobolectricUtil.runAllBackgroundAndUi();

        verify(fixture.mMockManager, times(2)).getAppUpdateInfo();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.IN_APP_UPDATE_FLOW)
    public void testOnResume_doesNotResetFlowStartingWhilePending() {
        PendingAppUpdateInfoFixture fixture = setupPendingAppUpdateInfoQuery();

        InAppUpdateController controller = createController();

        // First click begins flow and sets mIsFlowStarting = true.
        controller.onMenuItemClicked(null);
        RobolectricUtil.runAllBackgroundAndUi();
        verify(fixture.mMockManager, times(1)).getAppUpdateInfo();

        // Second click is debounced.
        controller.onMenuItemClicked(null);
        RobolectricUtil.runAllBackgroundAndUi();
        verify(fixture.mMockManager, times(1)).getAppUpdateInfo();

        // Background and foreground Activity without the task completing.
        mActivityController.pause().stop();
        mActivityController.restart().start().resume();
        controller.onResume();
        RobolectricUtil.runAllBackgroundAndUi();
        // onResume invokes getAppUpdateInfo() for resume check, but does NOT reset mIsFlowStarting.
        verify(fixture.mMockManager, times(2)).getAppUpdateInfo();

        // onResume does not reset mIsFlowStarting while task is pending; clicks remain debounced.
        controller.onMenuItemClicked(null);
        RobolectricUtil.runAllBackgroundAndUi();
        verify(fixture.mMockManager, times(2)).getAppUpdateInfo();

        // Complete the pending task to reset mIsFlowStarting to false.
        fixture.mCompleteCaptor.getValue().onComplete(fixture.mMockTask);
        RobolectricUtil.runAllBackgroundAndUi();

        // After completion, mIsFlowStarting is reset to false, allowing subsequent clicks.
        controller.onMenuItemClicked(null);
        RobolectricUtil.runAllBackgroundAndUi();
        verify(fixture.mMockManager, times(3)).getAppUpdateInfo();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.IN_APP_UPDATE_FLOW)
    public void testCheckAndStartUpdateFlow_activityFinishesBeforeCallback_doesNotShowSnackbar() {
        setupUpdateDownloaded();

        InAppUpdateController controller = createController();
        controller.checkAndStartUpdateFlow();
        // Activity begins finishing before main looper idles the callback.
        mActivity.finish();
        RobolectricUtil.runAllBackgroundAndUi();

        verify(mSnackbarManager, never()).showSnackbar(any());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.IN_APP_UPDATE_FLOW)
    public void testOnMenuItemClicked_unavailableTriggersFallback() {
        mFakeAppUpdateManager.setUpdateNotAvailable();

        var watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        InAppUpdateController.HISTOGRAM_APP_MENU_ACTION,
                        InAppUpdateController.AppMenuAction.INTENT_FALLBACK);

        AtomicBoolean fallbackCalled = new AtomicBoolean(false);
        InAppUpdateController controller = createController();
        controller.onMenuItemClicked(() -> fallbackCalled.set(true));
        RobolectricUtil.runAllBackgroundAndUi();

        watcher.assertExpected();
        assertTrue(fallbackCalled.get());
    }

    @Test
    @DisableFeatures(ChromeFeatureList.IN_APP_UPDATE_FLOW)
    public void testOnMenuItemClicked_ineligibleTriggersFallbackWithoutLoggingHistogram() {
        var watcher =
                HistogramWatcher.newBuilder()
                        .expectNoRecords(InAppUpdateController.HISTOGRAM_APP_MENU_ACTION)
                        .build();

        AtomicBoolean fallbackCalled = new AtomicBoolean(false);
        InAppUpdateController controller = createController();
        controller.onMenuItemClicked(() -> fallbackCalled.set(true));
        RobolectricUtil.runAllBackgroundAndUi();
        assertTrue(fallbackCalled.get());

        // Passing null fallback must not throw NullPointerException.
        controller.onMenuItemClicked(null);
        RobolectricUtil.runAllBackgroundAndUi();

        watcher.assertExpected();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.IN_APP_UPDATE_FLOW)
    public void testOnMenuItemClicked_unavailableWithNullFallback_doesNotLogFallbackHistogram() {
        mFakeAppUpdateManager.setUpdateNotAvailable();
        var watcher =
                HistogramWatcher.newBuilder()
                        .expectNoRecords(InAppUpdateController.HISTOGRAM_APP_MENU_ACTION)
                        .build();

        InAppUpdateController controller = createController();
        controller.onMenuItemClicked(null);
        RobolectricUtil.runAllBackgroundAndUi();

        watcher.assertExpected();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.IN_APP_UPDATE_FLOW)
    public void testCheckAndStartUpdateFlow_destroyBeforeCallback_doesNotShowSnackbar() {
        setupUpdateDownloaded();

        InAppUpdateController controller = createController();
        controller.checkAndStartUpdateFlow();
        controller.destroy();
        RobolectricUtil.runAllBackgroundAndUi();

        verify(mSnackbarManager, never()).showSnackbar(any());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.IN_APP_UPDATE_FLOW)
    public void testHandleActivityResult_resultOk_recordsAcceptedAndRegistersInstallListener() {
        InAppUpdateController controller = createController();
        assertNull(controller.getInstallListenerForTesting());

        var watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        InAppUpdateController.HISTOGRAM_DOWNLOAD_RESULT,
                        InAppUpdateController.DownloadResult.PROMPT_ACCEPTED);

        controller.handleActivityResult(
                InAppUpdateController.REQUEST_CODE_IN_APP_UPDATE, Activity.RESULT_OK);

        watcher.assertExpected();
        assertNotNull(controller.getInstallListenerForTesting());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.IN_APP_UPDATE_FLOW)
    public void testOnResume_completeUpdateFailure_recordsFailureBackoff() {
        AppUpdateManager mockManager = setMockManagerReporting(InstallStatus.DOWNLOADED);
        when(mockManager.completeUpdate())
                .thenReturn(Tasks.forException(new RuntimeException("Disk full")));

        InAppUpdateController controller = createController();
        controller.onResume();
        RobolectricUtil.runAllBackgroundAndUi();

        verify(mSnackbarManager).showSnackbar(mSnackbarCaptor.capture());
        Snackbar snackbar = mSnackbarCaptor.getValue();

        snackbar.getController().onAction(null);
        RobolectricUtil.runAllBackgroundAndUi();

        assertFalse(InAppUpdatePolicy.isDiscoveryPromptAllowed());
        assertTrue(InAppUpdatePolicy.isRestartPromptAllowed());
        assertTrue(InAppUpdatePolicy.isUpdateDownloaded());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.IN_APP_UPDATE_FLOW)
    public void testCheckAndStartUpdateFlow_failure_doesNotDropExistingListener() {
        InAppUpdateController controller = createController();
        controller.handleActivityResult(
                InAppUpdateController.REQUEST_CODE_IN_APP_UPDATE, Activity.RESULT_OK);
        assertNotNull(controller.getInstallListenerForTesting());

        AppUpdateManager mockManager = mock(AppUpdateManager.class);
        when(mockManager.getAppUpdateInfo())
                .thenReturn(Tasks.forException(new RuntimeException("Play Store unavailable")));
        InAppUpdateController.setAppUpdateManagerForTesting(mockManager);

        controller.checkAndStartUpdateFlow();
        RobolectricUtil.runAllBackgroundAndUi();

        assertNotNull(controller.getInstallListenerForTesting());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.IN_APP_UPDATE_FLOW)
    public void testCheckAndStartUpdateFlow_activityChangingConfigurations_doesNothing() {
        withConfigurationChangingActivity(
                activity -> {
                    activity.setIsChangingConfigurations(true);
                    setupUpdateDownloaded();

                    InAppUpdateController controller = createController(activity);
                    controller.checkAndStartUpdateFlow();
                    RobolectricUtil.runAllBackgroundAndUi();

                    verify(mSnackbarManager, never()).showSnackbar(any());
                });
    }

    private static class ConfigurationChangingActivity extends Activity {
        private boolean mIsChangingConfigurations;

        void setIsChangingConfigurations(boolean isChangingConfigurations) {
            mIsChangingConfigurations = isChangingConfigurations;
        }

        @Override
        public boolean isChangingConfigurations() {
            return mIsChangingConfigurations;
        }
    }

    @Test
    @EnableFeatures(ChromeFeatureList.IN_APP_UPDATE_FLOW)
    public void testOnResume_restartSnackbarActive_doesNotQueryAppUpdateInfo() {
        AppUpdateManager mockManager = setMockManagerReporting(InstallStatus.DOWNLOADED);

        var watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        InAppUpdateSnackbarController.HISTOGRAM_RESTART_SNACKBAR_EVENT,
                        InAppUpdateSnackbarEvent.IMPRESSION);

        InAppUpdateController controller = createController();
        controller.onResume();
        RobolectricUtil.runAllBackgroundAndUi();

        watcher.assertExpected();
        assertNotNull(controller.getRestartSnackbarControllerForTesting());
        verify(mSnackbarManager, times(1)).showSnackbar(any());
        verify(mockManager, times(1)).getAppUpdateInfo();

        // Second onResume while restart prompt is active should return early without IPC or
        // showing a duplicate snackbar.
        controller.onResume();
        RobolectricUtil.runAllBackgroundAndUi();

        verify(mSnackbarManager, times(1)).showSnackbar(any());
        verify(mockManager, times(1)).getAppUpdateInfo();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.IN_APP_UPDATE_FLOW)
    public void testOnResume_throttledByCooldown_doesNotQueryAppUpdateInfo() {
        AppUpdateManager mockManager = setMockManagerReporting(InstallStatus.UNKNOWN);

        InAppUpdateController controller = createController();
        controller.onResume();
        RobolectricUtil.runAllBackgroundAndUi();

        verify(mockManager, times(1)).getAppUpdateInfo();

        // Immediate second onResume call should be throttled by cooldown.
        controller.onResume();
        RobolectricUtil.runAllBackgroundAndUi();

        verify(mockManager, times(1)).getAppUpdateInfo();

        // Advance timestamp past cooldown (default 5 minutes).
        InAppUpdateController.setLastResumeCheckTimestampMsForTesting(
                TimeUtils.elapsedRealtimeMillis() - TimeUnit.MINUTES.toMillis(6));
        controller.onResume();
        RobolectricUtil.runAllBackgroundAndUi();

        verify(mockManager, times(2)).getAppUpdateInfo();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.IN_APP_UPDATE_FLOW)
    public void testOnResume_cooldownPersistsAcrossInstancesAndResets() {
        AppUpdateManager mockManager = setMockManagerReporting(InstallStatus.UNKNOWN);

        InAppUpdateController controller1 = createController();
        controller1.onResume();
        RobolectricUtil.runAllBackgroundAndUi();

        verify(mockManager, times(1)).getAppUpdateInfo();

        // Simulate activity recreation (e.g. rotation): a new controller instance is created.
        InAppUpdateController controller2 = createController();
        controller2.onResume();
        RobolectricUtil.runAllBackgroundAndUi();

        // Second instance should be throttled by static resume cooldown.
        verify(mockManager, times(1)).getAppUpdateInfo();

        // Calling resetResumeCooldownForTesting() clears the cooldown, allowing onResume to
        // proceed.
        InAppUpdateController.resetResumeCooldownForTesting();
        controller2.onResume();
        RobolectricUtil.runAllBackgroundAndUi();

        verify(mockManager, times(2)).getAppUpdateInfo();

        // New instance after cooldown expires (e.g. advance 6 minutes) should also query Play Core.
        InAppUpdateController controller3 = createController();
        InAppUpdateController.setLastResumeCheckTimestampMsForTesting(
                TimeUtils.elapsedRealtimeMillis() - TimeUnit.MINUTES.toMillis(6));
        controller3.onResume();
        RobolectricUtil.runAllBackgroundAndUi();

        verify(mockManager, times(3)).getAppUpdateInfo();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.IN_APP_UPDATE_FLOW)
    @CommandLineFlags.Add({InAppUpdatePolicy.FORCE_IN_APP_UPDATE})
    public void testOnResume_forceUpdate_bypassesCooldown() {
        AppUpdateManager mockManager = setMockManagerReporting(InstallStatus.UNKNOWN);

        InAppUpdateController controller = createController();
        controller.onResume();
        RobolectricUtil.runAllBackgroundAndUi();

        verify(mockManager, times(1)).getAppUpdateInfo();

        // Immediate second onResume call should NOT be throttled because force update is active.
        controller.onResume();
        RobolectricUtil.runAllBackgroundAndUi();

        verify(mockManager, times(2)).getAppUpdateInfo();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.IN_APP_UPDATE_FLOW)
    public void testOnMenuItemClicked_activityChangingConfigurations_doesNothing() {
        withConfigurationChangingActivity(
                activity -> {
                    activity.setIsChangingConfigurations(true);
                    setupUpdateAvailable();

                    AtomicBoolean fallbackCalled = new AtomicBoolean(false);
                    InAppUpdateController controller = createController(activity);
                    controller.onMenuItemClicked(() -> fallbackCalled.set(true));
                    RobolectricUtil.runAllBackgroundAndUi();

                    assertFalse(fallbackCalled.get());
                    verify(mSnackbarManager, never()).showSnackbar(any());
                });
    }

    @Test
    @EnableFeatures(ChromeFeatureList.IN_APP_UPDATE_FLOW)
    public void testOnMenuItemClicked_typeNotAllowed_triggersFallback() {
        AppUpdateInfo mockInfo = mock(AppUpdateInfo.class);
        when(mockInfo.installStatus()).thenReturn(InstallStatus.UNKNOWN);
        when(mockInfo.updateAvailability()).thenReturn(UpdateAvailability.UPDATE_AVAILABLE);
        when(mockInfo.isUpdateTypeAllowed(any())).thenReturn(false);

        AppUpdateManager mockManager = mock(AppUpdateManager.class);
        when(mockManager.getAppUpdateInfo()).thenReturn(Tasks.forResult(mockInfo));
        InAppUpdateController.setAppUpdateManagerForTesting(mockManager);

        var watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        InAppUpdateController.HISTOGRAM_APP_MENU_ACTION,
                        InAppUpdateController.AppMenuAction.INTENT_FALLBACK);

        AtomicBoolean fallbackCalled = new AtomicBoolean(false);
        InAppUpdateController controller = createController();
        controller.onMenuItemClicked(() -> fallbackCalled.set(true));
        RobolectricUtil.runAllBackgroundAndUi();

        watcher.assertExpected();
        assertTrue(fallbackCalled.get());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.IN_APP_UPDATE_FLOW)
    public void testOnMenuItemClicked_flowStartFails_triggersFallback() throws Exception {
        assertMenuStartFlowFailure(
                mockManager ->
                        when(mockManager.startUpdateFlowForResult(
                                        any(), any(Activity.class), any(), anyInt()))
                                .thenReturn(false),
                InAppUpdateController.DownloadResult.START_FAILED);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.IN_APP_UPDATE_FLOW)
    public void
            testOnMenuItemClicked_sendIntentException_recordsSendIntentFailedAndTriggersFallback()
                    throws Exception {
        assertMenuStartFlowFailure(
                mockManager ->
                        doThrow(new IntentSender.SendIntentException("Intent failed"))
                                .when(mockManager)
                                .startUpdateFlowForResult(
                                        any(), any(Activity.class), any(), anyInt()),
                InAppUpdateController.DownloadResult.SEND_INTENT_FAILED);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.IN_APP_UPDATE_FLOW)
    public void testOnMenuItemClicked_runtimeException_recordsStartExceptionAndTriggersFallback()
            throws Exception {
        assertMenuStartFlowFailure(
                mockManager ->
                        doThrow(new RuntimeException("Crash"))
                                .when(mockManager)
                                .startUpdateFlowForResult(
                                        any(), any(Activity.class), any(), anyInt()),
                InAppUpdateController.DownloadResult.START_EXCEPTION);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.IN_APP_UPDATE_FLOW)
    public void testOnMenuItemClicked_completeUpdateFails_triggersFallback() {
        AppUpdateManager mockManager = setMockManagerReporting(InstallStatus.DOWNLOADED);
        when(mockManager.completeUpdate())
                .thenReturn(Tasks.forException(new RuntimeException("Complete failed")));

        var watcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                InAppUpdateController.HISTOGRAM_APP_MENU_ACTION,
                                InAppUpdateController.AppMenuAction.TRIGGER_RESTART)
                        .expectIntRecord(
                                InAppUpdateController.HISTOGRAM_APP_MENU_ACTION,
                                InAppUpdateController.AppMenuAction.RESTART_FAILED)
                        .build();

        AtomicBoolean fallbackCalled = new AtomicBoolean(false);
        InAppUpdateController controller = createController();
        controller.onMenuItemClicked(() -> fallbackCalled.set(true));
        RobolectricUtil.runAllBackgroundAndUi();

        watcher.assertExpected();
        assertTrue(fallbackCalled.get());
        assertFalse(InAppUpdatePolicy.isDiscoveryPromptAllowed());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.IN_APP_UPDATE_FLOW)
    public void testOnMenuItemClicked_downloadedWithActiveRestartSnackbar_dismissesSnackbar() {
        AppUpdateManager mockManager = setMockManagerReporting(InstallStatus.DOWNLOADED);
        when(mockManager.completeUpdate()).thenReturn(Tasks.forResult(null));

        InAppUpdateController controller = createController();
        controller.onResume();
        RobolectricUtil.runAllBackgroundAndUi();

        InAppUpdateSnackbarController restartController =
                controller.getRestartSnackbarControllerForTesting();
        assertNotNull(restartController);

        controller.onMenuItemClicked(null);
        RobolectricUtil.runAllBackgroundAndUi();

        assertNull(controller.getRestartSnackbarControllerForTesting());
        verify(mSnackbarManager).dismissSnackbars(eq(restartController));
        verify(mMockRestartScheduler).cancelTask();
        verify(mockManager).completeUpdate();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.IN_APP_UPDATE_FLOW)
    public void testCheckAndStartUpdateFlow_restartModeBackground_setsFlagAndSuppressesSnackbar() {
        ChromeFeatureList.sInAppUpdateRestartMode.setForTesting("background");
        setupUpdateDownloaded();

        InAppUpdateController controller = createController();
        controller.checkAndStartUpdateFlow();
        RobolectricUtil.runAllBackgroundAndUi();

        verify(mSnackbarManager, never()).showSnackbar(any());
        assertTrue(InAppUpdatePolicy.isUpdateDownloaded());
        verify(mMockRestartScheduler).start();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.IN_APP_UPDATE_FLOW)
    public void testInstallListener_restartModeBackground_setsFlagAndSuppressesSnackbar() {
        ChromeFeatureList.sInAppUpdateRestartMode.setForTesting("background");
        InAppUpdateController controller = createController();
        startFlexibleDownload(controller);
        mFakeAppUpdateManager.downloadCompletes();
        RobolectricUtil.runAllBackgroundAndUi();

        assertTrue(InAppUpdatePolicy.isUpdateDownloaded());
        assertNull(controller.getRestartSnackbarControllerForTesting());
        verify(mMockRestartScheduler).start();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.IN_APP_UPDATE_FLOW)
    public void testOnResume_restartModeBackground_setsFlagAndSuppressesSnackbar() {
        ChromeFeatureList.sInAppUpdateRestartMode.setForTesting("background");
        setupUpdateDownloaded();

        InAppUpdateController controller = createController();
        controller.onResume();
        RobolectricUtil.runAllBackgroundAndUi();

        verify(mSnackbarManager, never()).showSnackbar(any());
        assertTrue(InAppUpdatePolicy.isUpdateDownloaded());
        verify(mMockRestartScheduler).start();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.IN_APP_UPDATE_FLOW)
    public void
            testOnMenuItemClicked_completeUpdateFailsAfterActivityFinished_restoresFlagWithoutFallback() {
        InAppUpdatePolicy.setUpdateDownloaded(true);
        TaskCompletionSource<Void> source = setupDownloadedWithPendingCompleteUpdate();
        InAppUpdateController controller = createController();
        AtomicBoolean fallbackCalled = new AtomicBoolean(false);
        controller.onMenuItemClicked(() -> fallbackCalled.set(true));
        RobolectricUtil.runAllBackgroundAndUi();
        assertFalse(InAppUpdatePolicy.isUpdateDownloaded());

        mActivity.finish();
        source.setException(new RuntimeException("Install failure"));
        RobolectricUtil.runAllBackgroundAndUi();

        assertTrue(InAppUpdatePolicy.isUpdateDownloaded());
        assertFalse(fallbackCalled.get());
        assertFalse(InAppUpdatePolicy.isDiscoveryPromptAllowed());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.IN_APP_UPDATE_FLOW)
    public void testRestartSnackbarAction_cancelsSchedulerTaskOnlyWhenNotDestroyed() {
        setupUpdateDownloaded();

        InAppUpdateController controller = createController();
        controller.checkAndStartUpdateFlow();
        RobolectricUtil.runAllBackgroundAndUi();

        verify(mSnackbarManager).showSnackbar(mSnackbarCaptor.capture());
        Snackbar snackbar = mSnackbarCaptor.getValue();

        // Active activity -> cancels task.
        snackbar.getController().onAction(null);
        RobolectricUtil.runAllBackgroundAndUi();
        verify(mMockRestartScheduler, times(1)).cancelTask();

        // Destroyed activity -> does not cancel task.
        controller.destroy();
        snackbar.getController().onAction(null);
        RobolectricUtil.runAllBackgroundAndUi();
        verify(mMockRestartScheduler, times(1)).cancelTask();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.IN_APP_UPDATE_FLOW)
    public void testCheckAndStartUpdateFlow_clearsFlagWhenNotDownloaded() {
        assertClearsDownloadedFlagWhenNotDownloaded(InAppUpdateController::checkAndStartUpdateFlow);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.IN_APP_UPDATE_FLOW)
    public void testOnResume_clearsFlagWhenNotDownloaded() {
        assertClearsDownloadedFlagWhenNotDownloaded(InAppUpdateController::onResume);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.IN_APP_UPDATE_FLOW)
    public void testInstallListener_installed_clearsDownloadedFlagAndUnregistersListener() {
        InAppUpdateController controller = createController();
        startFlexibleDownload(controller);

        InstallStateUpdatedListener listener = controller.getInstallListenerForTesting();
        assertNotNull(listener);

        InAppUpdatePolicy.setUpdateDownloaded(true);
        InstallState mockState = mock(InstallState.class);
        when(mockState.installStatus()).thenReturn(InstallStatus.INSTALLED);
        listener.onStateUpdate(mockState);

        assertFalse(InAppUpdatePolicy.isUpdateDownloaded());
        assertNull(controller.getInstallListenerForTesting());
    }

    // Play Core initialization and getAppUpdateInfo() must not run synchronously on the UI thread
    // during onResume() so Play Core's PackageManager IPCs and HandlerThread startup cannot cause
    // ANRs.
    @Test
    @EnableFeatures(ChromeFeatureList.IN_APP_UPDATE_FLOW)
    public void testOnResume_defersPlayCoreQueryOffUiThread() {
        AppUpdateManager mockManager = setMockManagerReporting(InstallStatus.DOWNLOADED);

        InAppUpdateController controller = createController();
        controller.onResume();
        verify(mockManager, never()).getAppUpdateInfo();

        RobolectricUtil.runAllBackgroundAndUi();

        verify(mockManager).getAppUpdateInfo();
        verify(mSnackbarManager).showSnackbar(any());
    }

    private AppUpdateManager setMockManagerFailingQuery(boolean throwSynchronously) {
        AppUpdateManager mockManager = mock(AppUpdateManager.class);
        if (throwSynchronously) {
            when(mockManager.getAppUpdateInfo())
                    .thenThrow(new RuntimeException("Play Core query failed"));
        } else {
            when(mockManager.getAppUpdateInfo())
                    .thenReturn(Tasks.forException(new RuntimeException("Play Store unavailable")));
        }
        InAppUpdateController.setAppUpdateManagerForTesting(mockManager);
        return mockManager;
    }

    private boolean clickMenuItemAndDrain(InAppUpdateController controller) {
        AtomicBoolean fallbackCalled = new AtomicBoolean(false);
        controller.onMenuItemClicked(() -> fallbackCalled.set(true));
        RobolectricUtil.runAllBackgroundAndUi();
        return fallbackCalled.get();
    }

    // If the Activity finishes while the Play Core query task is queued on a worker thread, no
    // fallback or UI action should run once the background task returns to the UI thread.
    @Test
    @EnableFeatures(ChromeFeatureList.IN_APP_UPDATE_FLOW)
    public void testOnMenuItemClicked_activityFinishesBeforeBackgroundQueryRuns_doesNotFallback() {
        setMockManagerFailingQuery(/* throwSynchronously= */ false);

        AtomicBoolean fallbackCalled = new AtomicBoolean(false);
        InAppUpdateController controller = createController();
        controller.onMenuItemClicked(() -> fallbackCalled.set(true));
        mActivity.finish();
        RobolectricUtil.runAllBackgroundAndUi();

        assertFalse(fallbackCalled.get());
    }

    // A synchronous RuntimeException thrown by Play Core on the worker thread must still clear the
    // in-flight debounce flag and fall back to the Play Store intent on the UI thread.
    @Test
    @EnableFeatures(ChromeFeatureList.IN_APP_UPDATE_FLOW)
    public void testOnMenuItemClicked_playCoreThrowsSynchronously_triggersFallbackAndResetsGuard() {
        AppUpdateManager mockManager = setMockManagerFailingQuery(/* throwSynchronously= */ true);
        InAppUpdateController controller = createController();

        assertTrue(clickMenuItemAndDrain(controller));
        // Subsequent tap is not stuck debounced.
        assertTrue(clickMenuItemAndDrain(controller));
        verify(mockManager, times(2)).getAppUpdateInfo();
    }

    // When Play Store is unavailable, Play Core fails getAppUpdateInfo() asynchronously; the app
    // menu path must log the fallback metric, run the Play Store intent fallback, and allow later
    // taps.
    @Test
    @EnableFeatures(ChromeFeatureList.IN_APP_UPDATE_FLOW)
    public void testOnMenuItemClicked_playCoreFailsAsynchronously_triggersFallbackAndResetsGuard() {
        AppUpdateManager mockManager = setMockManagerFailingQuery(/* throwSynchronously= */ false);
        var watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        InAppUpdateController.HISTOGRAM_APP_MENU_ACTION,
                        InAppUpdateController.AppMenuAction.INTENT_FALLBACK);
        InAppUpdateController controller = createController();

        assertTrue(clickMenuItemAndDrain(controller));
        watcher.assertExpected();
        // Subsequent tap is not stuck debounced.
        assertTrue(clickMenuItemAndDrain(controller));
        verify(mockManager, times(2)).getAppUpdateInfo();
    }

    // If the user backgrounds Chrome while the worker task is still queued, the UI-thread hop must
    // skip launching the fallback on the stopped Activity while still resetting the tap guard.
    @Test
    @EnableFeatures(ChromeFeatureList.IN_APP_UPDATE_FLOW)
    public void
            testOnMenuItemClicked_activityStoppedBeforeBackgroundReturns_skipsFallbackAndResetsGuard() {
        verifyMenuClickAfterStopSkipsFallbackAndResetsGuard(/* throwSynchronously= */ false);
    }

    // If Play Core throws synchronously on the worker thread after the Activity is stopped, the
    // UI-thread exception handler must still clear the tap guard without launching the fallback on
    // the stopped Activity.
    @Test
    @EnableFeatures(ChromeFeatureList.IN_APP_UPDATE_FLOW)
    public void
            testOnMenuItemClicked_playCoreThrowsSynchronouslyAfterStop_skipsFallbackAndResetsGuard() {
        verifyMenuClickAfterStopSkipsFallbackAndResetsGuard(/* throwSynchronously= */ true);
    }

    private void verifyMenuClickAfterStopSkipsFallbackAndResetsGuard(boolean throwSynchronously) {
        AppUpdateManager mockManager = setMockManagerFailingQuery(throwSynchronously);
        AtomicBoolean fallbackCalled = new AtomicBoolean(false);
        InAppUpdateController controller = createController();

        controller.onMenuItemClicked(() -> fallbackCalled.set(true));
        ApplicationStatus.onStateChangeForTesting(mActivity, ActivityState.STOPPED);
        RobolectricUtil.runAllBackgroundAndUi();
        assertFalse(fallbackCalled.get());

        // Once resumed, subsequent taps proceed normally.
        ApplicationStatus.onStateChangeForTesting(mActivity, ActivityState.RESUMED);
        assertTrue(clickMenuItemAndDrain(controller));
        verify(mockManager, times(2)).getAppUpdateInfo();
    }

    // Because Task listeners are unscoped (avoiding GMS SupportLifecycleFragmentImpl on the UI
    // thread), a pending menu query failing while the Activity is stopped must skip fallback while
    // the unscoped onComplete listener still clears the tap guard.
    @Test
    @EnableFeatures(ChromeFeatureList.IN_APP_UPDATE_FLOW)
    public void testOnMenuItemClicked_activityStopsWhileTaskInFlight_skipsFallbackAndResetsGuard() {
        TaskCompletionSource<AppUpdateInfo> failureSource = new TaskCompletionSource<>();
        AppUpdateManager mockManager = mock(AppUpdateManager.class);
        when(mockManager.getAppUpdateInfo())
                .thenReturn(failureSource.getTask())
                .thenReturn(Tasks.forException(new RuntimeException("Play Store unavailable")));
        InAppUpdateController.setAppUpdateManagerForTesting(mockManager);

        AtomicBoolean fallbackCalled = new AtomicBoolean(false);
        InAppUpdateController controller = createController();
        controller.onMenuItemClicked(() -> fallbackCalled.set(true));
        RobolectricUtil.runAllBackgroundAndUi();

        ApplicationStatus.onStateChangeForTesting(mActivity, ActivityState.STOPPED);
        failureSource.setException(new RuntimeException("Play Store unavailable"));
        RobolectricUtil.runAllBackgroundAndUi();
        assertFalse(fallbackCalled.get());

        ApplicationStatus.onStateChangeForTesting(mActivity, ActivityState.RESUMED);
        assertTrue(clickMenuItemAndDrain(controller));
    }

    // Because Task listeners are unscoped, a pending resume query succeeding while the Activity is
    // stopped must return early without inspecting AppUpdateInfo or showing UI.
    @Test
    @EnableFeatures(ChromeFeatureList.IN_APP_UPDATE_FLOW)
    public void testOnResume_activityStopsWhileTaskInFlight_skipsSuccessCallback() {
        TaskCompletionSource<AppUpdateInfo> successSource = new TaskCompletionSource<>();
        AppUpdateManager mockManager = mock(AppUpdateManager.class);
        AppUpdateInfo mockInfo = mock(AppUpdateInfo.class);
        when(mockManager.getAppUpdateInfo()).thenReturn(successSource.getTask());
        InAppUpdateController.setAppUpdateManagerForTesting(mockManager);

        InAppUpdateController controller = createController();
        controller.onResume();
        RobolectricUtil.runAllBackgroundAndUi();

        ApplicationStatus.onStateChangeForTesting(mActivity, ActivityState.STOPPED);
        successSource.setResult(mockInfo);
        RobolectricUtil.runAllBackgroundAndUi();

        verifyNoInteractions(mockInfo);
        assertFalse(InAppUpdatePolicy.isUpdateDownloaded());
        verify(mSnackbarManager, never()).showSnackbar(any());
    }
}
