// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.segmentation_platform;

import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyBoolean;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.clearInvocations;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;
import static org.robolectric.Shadows.shadowOf;

import android.os.Handler;
import android.os.Looper;

import org.junit.Assert;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.Mockito;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;

import org.chromium.base.UserDataHost;
import org.chromium.base.supplier.OneshotSupplier;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.RobolectricUtil;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.preferences.Pref;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.reader_mode.ReaderModeActionRateLimiter;
import org.chromium.chrome.browser.reader_mode.ReaderModeManager;
import org.chromium.chrome.browser.reader_mode.ReaderModeMetrics;
import org.chromium.chrome.browser.reader_mode.ReaderModeTabUtils;
import org.chromium.chrome.browser.reader_mode.ReaderModeTabUtilsJni;
import org.chromium.chrome.browser.reader_mode.TabDistillabilityProvider;
import org.chromium.chrome.browser.segmentation_platform.ContextualPageActionController.ActionProvider;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.toolbar.adaptive.AdaptiveToolbarButtonVariant;
import org.chromium.components.prefs.PrefService;
import org.chromium.components.ukm.UkmRecorder;
import org.chromium.components.ukm.UkmRecorderJni;
import org.chromium.components.user_prefs.UserPrefs;
import org.chromium.components.user_prefs.UserPrefsJni;
import org.chromium.components.web_distiller.content.DistillablePageUtils;
import org.chromium.components.web_distiller.content.DistillablePageUtilsJni;
import org.chromium.components.web_distiller.core.DistillerHeuristicsType;
import org.chromium.components.web_distiller.core.WebDistillerUrlUtilsJni;
import org.chromium.content_public.browser.NavigationController;
import org.chromium.content_public.browser.WebContents;
import org.chromium.url.GURL;

import java.util.HashMap;
import java.util.concurrent.TimeoutException;

/** Unit tests for {@link ReaderModeActionProvider} */
@RunWith(BaseRobolectricTestRunner.class)
public class ReaderModeActionProviderTest {

    private static final GURL TEST_URL = new GURL("https://test.com");
    private static final GURL TEST_DISTILLER_URL = new GURL("chrome-distiller://test.com");

    @Rule public final MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private Tab mMockTab;
    @Mock private WebContents mMockWebContents;
    @Mock private NavigationController mMockNavigationController;
    @Mock private ReaderModeManager mMockReaderModeManager;
    @Mock private SignalAccumulator mMockSignalAccumulator;
    @Mock private Profile mProfile;
    @Mock private UserPrefs.Natives mUserPrefsJniMock;
    @Mock private PrefService mPrefService;
    @Mock private UkmRecorder.Natives mUkmRecorderJniMock;
    @Mock private ReaderModeTabUtilsJni mReaderModeTabUtilsJni;
    @Mock private WebDistillerUrlUtilsJni mWebDistillerUrlUtilsJni;
    @Mock private OneshotSupplier<Boolean> mButtonVisibilitySupplier;
    @Mock private ReaderModeActionRateLimiter mReaderModeActionRateLimiter;
    @Mock private DistillablePageUtils.Natives mDistillablePageUtilsJniMock;

    @Before
    @SuppressWarnings("DirectInvocationOnMock")
    public void setUp() {
        UkmRecorderJni.setInstanceForTesting(mUkmRecorderJniMock);
        ReaderModeTabUtilsJni.setInstanceForTesting(mReaderModeTabUtilsJni);
        WebDistillerUrlUtilsJni.setInstanceForTesting(mWebDistillerUrlUtilsJni);
        DistillablePageUtilsJni.setInstanceForTesting(mDistillablePageUtilsJniMock);

        when(mMockTab.getWebContents()).thenReturn(mMockWebContents);
        initializeReaderModeBackend();
        ReaderModeActionRateLimiter.setInstanceForTesting(mReaderModeActionRateLimiter);

        mMockTab.getUserDataHost()
                .setUserData(ReaderModeManager.USER_DATA_KEY, mMockReaderModeManager);
        when(mMockTab.getUrl()).thenReturn(TEST_URL);
        when(mMockWebContents.getNavigationController()).thenReturn(mMockNavigationController);
    }

    private void initializeReaderModeBackend() {
        UserDataHost userDataHost = new UserDataHost();
        when(mMockTab.getUserDataHost()).thenReturn(userDataHost);
        when(mMockTab.getProfile()).thenReturn(mProfile);
        UserPrefsJni.setInstanceForTesting(mUserPrefsJniMock);
        when(mUserPrefsJniMock.get(mProfile)).thenReturn(mPrefService);
        when(mPrefService.getBoolean(Pref.READER_FOR_ACCESSIBILITY)).thenReturn(false);

        TabDistillabilityProvider.from(mMockTab);
        ReaderModeTabUtils.setExcludeMobileFriendlyForTesting(true);
    }

    /** Uses the real rate limiter, backed by {@link #mPrefService}, instead of the mock. */
    private void useRealRateLimiter() {
        ReaderModeActionRateLimiter.setInstanceForTesting(null);
        when(mProfile.getOriginalProfile()).thenReturn(mProfile);
    }

    private void setReaderModeBackendSignal(boolean isDistillable) {
        TabDistillabilityProvider tabDistillabilityProvider =
                TabDistillabilityProvider.get(mMockTab);
        tabDistillabilityProvider.onIsPageDistillableResult(
                TEST_URL,
                isDistillable,
                /* isLast= */ true,
                /* isLongArticle= */ false,
                /* isMobileOptimized= */ false);
    }

    @Test
    public void testIsDistillableInvokesCallback() throws TimeoutException {
        HashMap<Integer, ActionProvider> providers = new HashMap<>();
        var provider = new ReaderModeActionProvider(mButtonVisibilitySupplier);
        providers.put(AdaptiveToolbarButtonVariant.READER_MODE, provider);
        SignalAccumulator accumulator = new SignalAccumulator(new Handler(), providers);
        setReaderModeBackendSignal(true);
        provider.getAction(mMockTab, accumulator);
        RobolectricUtil.runAllBackgroundAndUi();

        Assert.assertTrue(accumulator.getSignal(AdaptiveToolbarButtonVariant.READER_MODE));
    }

    @Test
    public void testChromeSchemeUrl_isNotDistillableImmediateResult() throws TimeoutException {
        when(mMockTab.getUrl()).thenReturn(new GURL("chrome://newtab"));

        HashMap<Integer, ActionProvider> providers = new HashMap<>();
        var provider = new ReaderModeActionProvider(mButtonVisibilitySupplier);
        providers.put(AdaptiveToolbarButtonVariant.READER_MODE, provider);
        SignalAccumulator accumulator = new SignalAccumulator(new Handler(), providers);
        provider.getAction(mMockTab, accumulator);
        RobolectricUtil.runAllBackgroundAndUi();

        Assert.assertFalse(accumulator.getSignal(AdaptiveToolbarButtonVariant.READER_MODE));
    }


    @Test
    public void testWaitForDistillabilityResult() throws TimeoutException {
        var provider = new ReaderModeActionProvider(mButtonVisibilitySupplier);
        // Get action before distillability is determined.
        provider.getAction(mMockTab, mMockSignalAccumulator);
        RobolectricUtil.runAllBackgroundAndUi();

        verify(mMockSignalAccumulator, never())
                .setSignal(eq(AdaptiveToolbarButtonVariant.READER_MODE), anyBoolean());

        // We should wait for distillability before setting a signal.
        setReaderModeBackendSignal(true);
        verify(mMockSignalAccumulator).setSignal(AdaptiveToolbarButtonVariant.READER_MODE, true);
    }

    @Test
    public void testReaderModeSignalRecordsMetricsOnCPASuccess() {
        when(mMockSignalAccumulator.hasTimedOut()).thenReturn(false);
        var provider = new ReaderModeActionProvider(mButtonVisibilitySupplier);

        HistogramWatcher watcher =
                HistogramWatcher.newBuilder()
                        .expectBooleanRecord(
                                "DomDistiller.Android.AnyPageSignalWithinTimeout", true)
                        .expectBooleanRecord(
                                "DomDistiller.Android.DistillablePageSignalWithinTimeout", true)
                        // First step in the CPA funnel which shows the page is eligible for
                        // distillation.
                        .expectIntRecord(
                                ReaderModeMetrics
                                        .READER_MODE_CONTEXTUAL_PAGE_ACTION_EVENT_HISTOGRAM,
                                ReaderModeMetrics.ReaderModeContextualPageActionEvent.ELIGIBLE)
                        .expectAnyRecord("DomDistiller.Time.TimeToProvideResultToAccumulator")
                        .build();
        setReaderModeBackendSignal(true);
        provider.getAction(mMockTab, mMockSignalAccumulator);
        RobolectricUtil.runAllBackgroundAndUi();

        verify(mMockSignalAccumulator).setSignal(AdaptiveToolbarButtonVariant.READER_MODE, true);
        watcher.assertExpected();
        verify(mUkmRecorderJniMock)
                .recordEventWithMultipleMetrics(
                        any(), eq("DomDistiller.Android.DistillabilityLatency"), any());
    }

    @Test
    public void testReaderModeSignalRecordsMetricsOnCPATimeout() {
        when(mMockSignalAccumulator.hasTimedOut()).thenReturn(true);
        var provider = new ReaderModeActionProvider(mButtonVisibilitySupplier);

        HistogramWatcher watcher =
                HistogramWatcher.newBuilder()
                        .expectBooleanRecord(
                                "DomDistiller.Android.AnyPageSignalWithinTimeout", false)
                        .expectBooleanRecord(
                                "DomDistiller.Android.DistillablePageSignalWithinTimeout", false)
                        .expectAnyRecord("DomDistiller.Time.TimeToProvideResultToAccumulator")
                        .build();
        setReaderModeBackendSignal(true);
        provider.getAction(mMockTab, mMockSignalAccumulator);
        RobolectricUtil.runAllBackgroundAndUi();

        verify(mMockSignalAccumulator).setSignal(AdaptiveToolbarButtonVariant.READER_MODE, true);
        watcher.assertExpected();
    }

    @Test
    public void testReaderModeDisabledOnDesktopPages() {
        ReaderModeTabUtils.setDistillerHeuristicsForTesting(DistillerHeuristicsType.OG_ARTICLE);
        when(mMockNavigationController.getUseDesktopUserAgent()).thenReturn(true);

        var provider = new ReaderModeActionProvider(mButtonVisibilitySupplier);

        setReaderModeBackendSignal(true);
        provider.getAction(mMockTab, mMockSignalAccumulator);
        RobolectricUtil.runAllBackgroundAndUi();

        verify(mMockSignalAccumulator).setSignal(AdaptiveToolbarButtonVariant.READER_MODE, false);
    }

    @Test
    public void testReaderModeDisabledOnDesktopPages_exceptIfHeuristicIsAlwaysTrue() {
        // Set heuristic to flag all sites as distillable.
        ReaderModeTabUtils.setDistillerHeuristicsForTesting(DistillerHeuristicsType.ALWAYS_TRUE);

        WebContents mockWebContents = mock(WebContents.class);
        NavigationController mockNavigationController = mock(NavigationController.class);
        // Set "request desktop page" on.
        when(mockNavigationController.getUseDesktopUserAgent()).thenReturn(true);
        when(mockWebContents.getNavigationController()).thenReturn(mockNavigationController);
        when(mMockTab.getWebContents()).thenReturn(mockWebContents);

        var provider = new ReaderModeActionProvider(mButtonVisibilitySupplier);

        setReaderModeBackendSignal(true);
        provider.getAction(mMockTab, mMockSignalAccumulator);
        RobolectricUtil.runAllBackgroundAndUi();

        verify(mMockSignalAccumulator).setSignal(AdaptiveToolbarButtonVariant.READER_MODE, true);
    }

    @Test
    public void testReaderModeManagerNoUpdateUiShown() {
        when(mPrefService.getBoolean(Pref.READER_FOR_ACCESSIBILITY)).thenReturn(true);
        var provider = new ReaderModeActionProvider(mButtonVisibilitySupplier);
        provider.onActionShown(mMockTab, AdaptiveToolbarButtonVariant.READER_MODE);
        verify(mReaderModeActionRateLimiter).onActionShown(/* isA11yOptedIn= */ true);
        shadowOf(Looper.getMainLooper()).runOneTask();
        verify(mMockReaderModeManager).onContextualPageActionShown(mButtonVisibilitySupplier, true);
        clearInvocations(mMockReaderModeManager);
    }

    @Test
    public void testOnActionShownActionShownInvokedForTimedOutAccumulator() {
        when(mMockSignalAccumulator.hasTimedOut()).thenReturn(true);
        var provider = new ReaderModeActionProvider(mButtonVisibilitySupplier);
        provider.getAction(mMockTab, mMockSignalAccumulator);
        RobolectricUtil.runAllBackgroundAndUi();
        provider.onActionShown(mMockTab, AdaptiveToolbarButtonVariant.UNKNOWN);
        shadowOf(Looper.getMainLooper()).runOneTask();

        verify(mMockReaderModeManager)
                .onContextualPageActionShown(mButtonVisibilitySupplier, false);
        clearInvocations(mMockReaderModeManager);
    }

    @Test
    public void testOnActionShown_suppressedPageStillNotifiesManager() {
        when(mReaderModeActionRateLimiter.isActionSuppressed(/* isA11yOptedIn= */ false))
                .thenReturn(true);
        var provider = new ReaderModeActionProvider(mButtonVisibilitySupplier);
        setReaderModeBackendSignal(/* isDistillable= */ true);
        provider.getAction(mMockTab, mMockSignalAccumulator);
        RobolectricUtil.runAllBackgroundAndUi();
        verify(mMockSignalAccumulator)
                .setSignal(AdaptiveToolbarButtonVariant.READER_MODE, /* signalValue= */ false);

        // The accumulator completes without timing out, so another action is shown. The manager
        // must still be told so the Custom Tab message fallback isn't held forever.
        provider.onActionShown(mMockTab, AdaptiveToolbarButtonVariant.UNKNOWN);
        shadowOf(Looper.getMainLooper()).runOneTask();

        verify(mMockReaderModeManager)
                .onContextualPageActionShown(mButtonVisibilitySupplier, false);
        verify(mReaderModeActionRateLimiter, never()).onActionShown(anyBoolean());
    }

    @Test
    public void testOnActionShown_otherActionWithoutSuppressionOrTimeoutDoesNotNotifyManager() {
        var provider = new ReaderModeActionProvider(mButtonVisibilitySupplier);
        setReaderModeBackendSignal(/* isDistillable= */ false);
        provider.getAction(mMockTab, mMockSignalAccumulator);
        RobolectricUtil.runAllBackgroundAndUi();

        provider.onActionShown(mMockTab, AdaptiveToolbarButtonVariant.UNKNOWN);
        shadowOf(Looper.getMainLooper()).runOneTask();

        verify(mMockReaderModeManager, never()).onContextualPageActionShown(any(), anyBoolean());
    }

    @Test
    public void testDestroy() {
        var provider = new ReaderModeActionProvider(mButtonVisibilitySupplier);
        provider.getAction(mMockTab, mMockSignalAccumulator);
        provider.destroy();
        RobolectricUtil.runAllBackgroundAndUi();

        setReaderModeBackendSignal(true);
        verify(mMockSignalAccumulator, never())
                .setSignal(eq(AdaptiveToolbarButtonVariant.READER_MODE), anyBoolean());
    }

    @Test
    public void testDistillableButSupressed() {
        when(mReaderModeActionRateLimiter.isActionSuppressed(/* isA11yOptedIn= */ false))
                .thenReturn(true);
        HistogramWatcher watcher =
                HistogramWatcher.newBuilder()
                        .expectBooleanRecord(
                                "DomDistiller.Android.AnyPageSignalWithinTimeout", true)
                        .expectBooleanRecord(
                                "DomDistiller.Android.DistillablePageSignalWithinTimeout", true)
                        .build();
        var provider = new ReaderModeActionProvider(mButtonVisibilitySupplier);
        // Get action before distillability is determined.
        provider.getAction(mMockTab, mMockSignalAccumulator);
        RobolectricUtil.runAllBackgroundAndUi();
        setReaderModeBackendSignal(true);
        verify(mMockSignalAccumulator)
                .setSignal(AdaptiveToolbarButtonVariant.READER_MODE, /* signalValue= */ false);
        verify(mMockSignalAccumulator, Mockito.times(0))
                .setSignal(AdaptiveToolbarButtonVariant.READER_MODE, true);
        watcher.assertExpected();
    }

    @Test
    public void testNotifyActionAvailable_passesA11ySettingToRateLimiter() {
        when(mPrefService.getBoolean(Pref.READER_FOR_ACCESSIBILITY)).thenReturn(true);
        ReaderModeActionProvider provider = new ReaderModeActionProvider(mButtonVisibilitySupplier);

        setReaderModeBackendSignal(/* isDistillable= */ true);
        provider.getAction(mMockTab, mMockSignalAccumulator);
        RobolectricUtil.runAllBackgroundAndUi();

        verify(mReaderModeActionRateLimiter).isActionSuppressed(/* isA11yOptedIn= */ true);
        verify(mMockSignalAccumulator)
                .setSignal(AdaptiveToolbarButtonVariant.READER_MODE, /* signalValue= */ true);
    }

    @Test
    @EnableFeatures({
        ChromeFeatureList.READER_MODE_CPA_REENTRY,
        ChromeFeatureList.READER_MODE_CPA_SNOOZE_POLICY
                + ":require_a11y_opt_in/true/a11y_opt_in_bypasses_limit/true"
    })
    public void testSnoozePolicy_requireA11yOptInRecordsSuppressedWhenNotOptedIn() {
        useRealRateLimiter();
        when(mPrefService.getBoolean(Pref.READER_FOR_ACCESSIBILITY)).thenReturn(false);
        ReaderModeActionProvider provider = new ReaderModeActionProvider(mButtonVisibilitySupplier);
        HistogramWatcher watcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                ReaderModeMetrics
                                        .READER_MODE_CONTEXTUAL_PAGE_ACTION_EVENT_HISTOGRAM,
                                ReaderModeMetrics.ReaderModeContextualPageActionEvent.ELIGIBLE)
                        .expectIntRecord(
                                ReaderModeMetrics
                                        .READER_MODE_CONTEXTUAL_PAGE_ACTION_EVENT_HISTOGRAM,
                                ReaderModeMetrics.ReaderModeContextualPageActionEvent.SUPPRESSED)
                        .build();

        setReaderModeBackendSignal(/* isDistillable= */ true);
        provider.getAction(mMockTab, mMockSignalAccumulator);
        RobolectricUtil.runAllBackgroundAndUi();

        verify(mMockSignalAccumulator)
                .setSignal(AdaptiveToolbarButtonVariant.READER_MODE, /* signalValue= */ false);
        watcher.assertExpected();
    }

    @Test
    @EnableFeatures({
        ChromeFeatureList.READER_MODE_CPA_REENTRY,
        ChromeFeatureList.READER_MODE_CPA_SNOOZE_POLICY
                + ":require_a11y_opt_in/true/a11y_opt_in_bypasses_limit/true"
    })
    public void testSnoozePolicy_requireA11yOptInDoesNotRecordSuppressedWhenNotDistillable() {
        useRealRateLimiter();
        when(mPrefService.getBoolean(Pref.READER_FOR_ACCESSIBILITY)).thenReturn(false);
        ReaderModeActionProvider provider = new ReaderModeActionProvider(mButtonVisibilitySupplier);
        HistogramWatcher watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        ReaderModeMetrics.READER_MODE_CONTEXTUAL_PAGE_ACTION_EVENT_HISTOGRAM,
                        ReaderModeMetrics.ReaderModeContextualPageActionEvent.NOT_ELIGIBLE);

        setReaderModeBackendSignal(/* isDistillable= */ false);
        provider.getAction(mMockTab, mMockSignalAccumulator);
        RobolectricUtil.runAllBackgroundAndUi();

        verify(mMockSignalAccumulator)
                .setSignal(AdaptiveToolbarButtonVariant.READER_MODE, /* signalValue= */ false);
        watcher.assertExpected();
    }

    @Test
    @EnableFeatures({
        ChromeFeatureList.READER_MODE_CPA_REENTRY,
        ChromeFeatureList.READER_MODE_CPA_SNOOZE_POLICY
                + ":require_a11y_opt_in/true/a11y_opt_in_bypasses_limit/true"
    })
    public void testSnoozePolicy_requireA11yOptInAllowsActionWhenOptedIn() {
        useRealRateLimiter();
        when(mPrefService.getBoolean(Pref.READER_FOR_ACCESSIBILITY)).thenReturn(true);
        ReaderModeActionProvider provider = new ReaderModeActionProvider(mButtonVisibilitySupplier);
        HistogramWatcher watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        ReaderModeMetrics.READER_MODE_CONTEXTUAL_PAGE_ACTION_EVENT_HISTOGRAM,
                        ReaderModeMetrics.ReaderModeContextualPageActionEvent.ELIGIBLE);

        setReaderModeBackendSignal(/* isDistillable= */ true);
        provider.getAction(mMockTab, mMockSignalAccumulator);
        RobolectricUtil.runAllBackgroundAndUi();

        verify(mMockSignalAccumulator)
                .setSignal(AdaptiveToolbarButtonVariant.READER_MODE, /* signalValue= */ true);
        watcher.assertExpected();
    }

    @Test
    public void testActionAlwaysAvailableInReadingMode() {
        var provider = new ReaderModeActionProvider(mButtonVisibilitySupplier);

        setReaderModeBackendSignal(false);
        provider.getAction(mMockTab, mMockSignalAccumulator);
        RobolectricUtil.runAllBackgroundAndUi();

        verify(mMockSignalAccumulator).setSignal(AdaptiveToolbarButtonVariant.READER_MODE, false);

        when(mMockTab.getUrl()).thenReturn(TEST_DISTILLER_URL);
        when(mWebDistillerUrlUtilsJni.isDistilledPage(any())).thenReturn(true);
        provider.getAction(mMockTab, mMockSignalAccumulator);
        RobolectricUtil.runAllBackgroundAndUi();

        verify(mMockSignalAccumulator).setSignal(AdaptiveToolbarButtonVariant.READER_MODE, true);
    }

    @Test
    public void testExitReaderMode_suppressesSignal() {
        var provider = new ReaderModeActionProvider(mButtonVisibilitySupplier);

        setReaderModeBackendSignal(true);
        provider.getAction(mMockTab, mMockSignalAccumulator);
        RobolectricUtil.runAllBackgroundAndUi();
        verify(mMockSignalAccumulator).setSignal(AdaptiveToolbarButtonVariant.READER_MODE, true);
        clearInvocations(mMockSignalAccumulator);

        when(mMockTab.getUrl()).thenReturn(TEST_DISTILLER_URL);
        when(mWebDistillerUrlUtilsJni.isDistilledPage(any()))
                .thenAnswer(
                        inv -> {
                            String url = inv.getArgument(0);
                            return url != null && url.startsWith("chrome-distiller:");
                        });
        when(mWebDistillerUrlUtilsJni.getOriginalUrlFromDistillerUrl(any())).thenReturn(TEST_URL);
        provider.getAction(mMockTab, mMockSignalAccumulator);
        verify(mMockSignalAccumulator).setSignal(AdaptiveToolbarButtonVariant.READER_MODE, true);
        clearInvocations(mMockSignalAccumulator);

        when(mMockTab.getUrl()).thenReturn(TEST_URL);
        provider.getAction(mMockTab, mMockSignalAccumulator);
        verify(mMockSignalAccumulator).setSignal(AdaptiveToolbarButtonVariant.READER_MODE, false);
    }

    @Test
    public void testExitReaderMode_navigatingToDifferentUrl_doesNotSuppressSignal() {
        var provider = new ReaderModeActionProvider(mButtonVisibilitySupplier);

        setReaderModeBackendSignal(true);
        provider.getAction(mMockTab, mMockSignalAccumulator);
        RobolectricUtil.runAllBackgroundAndUi();
        verify(mMockSignalAccumulator).setSignal(AdaptiveToolbarButtonVariant.READER_MODE, true);
        clearInvocations(mMockSignalAccumulator);

        when(mMockTab.getUrl()).thenReturn(TEST_DISTILLER_URL);
        when(mWebDistillerUrlUtilsJni.isDistilledPage(any()))
                .thenAnswer(
                        inv -> {
                            String url = inv.getArgument(0);
                            return url != null && url.startsWith("chrome-distiller:");
                        });
        when(mWebDistillerUrlUtilsJni.getOriginalUrlFromDistillerUrl(any())).thenReturn(TEST_URL);
        provider.getAction(mMockTab, mMockSignalAccumulator);
        verify(mMockSignalAccumulator).setSignal(AdaptiveToolbarButtonVariant.READER_MODE, true);
        clearInvocations(mMockSignalAccumulator);

        GURL otherUrl = new GURL("https://other.com");
        when(mMockTab.getUrl()).thenReturn(otherUrl);
        setReaderModeBackendSignal(true);
        provider.getAction(mMockTab, mMockSignalAccumulator);
        RobolectricUtil.runAllBackgroundAndUi();
        verify(mMockSignalAccumulator).setSignal(AdaptiveToolbarButtonVariant.READER_MODE, true);
    }
}
