// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.quick_delete;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.doAnswer;
import static org.mockito.Mockito.verify;

import static org.chromium.base.ThreadUtils.runOnUiThreadBlocking;
import static org.chromium.chrome.browser.quick_delete.QuickDeleteController.QUICK_DELETE_EVER_USED_PREF;

import android.os.Build.VERSION_CODES;

import androidx.test.filters.LargeTest;
import androidx.test.filters.MediumTest;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.stubbing.Answer;

import org.chromium.base.ThreadUtils;
import org.chromium.base.test.transit.ConditionalState;
import org.chromium.base.test.transit.TransitAsserts;
import org.chromium.base.test.util.Batch;
import org.chromium.base.test.util.CallbackHelper;
import org.chromium.base.test.util.CriteriaHelper;
import org.chromium.base.test.util.DisableIf;
import org.chromium.base.test.util.DisabledTest;
import org.chromium.base.test.util.Feature;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.base.test.util.MinAndroidSdkLevel;
import org.chromium.base.test.util.Restriction;
import org.chromium.chrome.browser.browsing_data.BrowsingDataBridge;
import org.chromium.chrome.browser.browsing_data.BrowsingDataBridgeJni;
import org.chromium.chrome.browser.browsing_data.BrowsingDataType;
import org.chromium.chrome.browser.browsing_data.ClearBrowsingDataFragment;
import org.chromium.chrome.browser.browsing_data.TimePeriod;
import org.chromium.chrome.browser.browsing_data.TimePeriodUtils;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.multiwindow.MultiWindowUtils;
import org.chromium.chrome.browser.preferences.Pref;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabTestUtils;
import org.chromium.chrome.test.ChromeJUnit4ClassRunner;
import org.chromium.chrome.test.transit.AutoResetCtaTransitTestRule;
import org.chromium.chrome.test.transit.ChromeTransitTestRules;
import org.chromium.chrome.test.transit.MultiProfileCleanupRule;
import org.chromium.chrome.test.transit.hub.RegularTabSwitcherStation;
import org.chromium.chrome.test.transit.ntp.RegularNewTabPageStation;
import org.chromium.chrome.test.transit.page.WebPageStation;
import org.chromium.chrome.test.transit.quick_delete.QuickDeleteDialogFacility;
import org.chromium.chrome.test.transit.quick_delete.QuickDeleteSnackbarFacility;
import org.chromium.chrome.test.transit.settings.SettingsFacility;
import org.chromium.components.browsing_data.DeleteBrowsingDataAction;
import org.chromium.components.user_prefs.UserPrefs;
import org.chromium.ui.base.DeviceFormFactor;
import org.chromium.ui.test.util.DeviceRestriction;

import java.util.concurrent.TimeUnit;
import java.util.concurrent.TimeoutException;

/** Tests for quick delete controller. */
@RunWith(ChromeJUnit4ClassRunner.class)
@Batch(Batch.PER_CLASS)
@DisableIf.Device(DeviceFormFactor.DESKTOP_FREEFORM) // crbug.com/511289665
public class QuickDeleteControllerTest {
    private static final long FIFTEEN_MINUTES_IN_MS = TimeUnit.MINUTES.toMillis(15);

    @Rule(order = 0)
    public AutoResetCtaTransitTestRule mCtaTestRule =
            ChromeTransitTestRules.autoResetCtaActivityRule();

    @Rule(order = 1)
    public MultiProfileCleanupRule mMultiProfileCleanupRule = new MultiProfileCleanupRule();

    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private BrowsingDataBridge.Natives mBrowsingDataBridgeMock;
    private final CallbackHelper mCallbackHelper = new CallbackHelper();
    private WebPageStation mSecondPage;
    private RegularTabSwitcherStation mTabSwitcher;
    private Profile mProfile;

    @Before
    public void setUp() {
        WebPageStation firstPage = mCtaTestRule.startOnBlankPage();

        BrowsingDataBridgeJni.setInstanceForTesting(mBrowsingDataBridgeMock);
        // Ensure that whenever the mock is asked to clear browsing data, the callback is
        // immediately called.
        doAnswer(
                        (Answer<Void>)
                                invocation -> {
                                    ((BrowsingDataBridge.OnClearBrowsingDataListener)
                                                    invocation.getArgument(1))
                                            .onBrowsingDataCleared();
                                    mCallbackHelper.notifyCalled();
                                    return null;
                                })
                .when(mBrowsingDataBridgeMock)
                .clearBrowsingData(any(), any(), any(), anyInt(), any(), any());

        // Set the time for the initial tab to be outside of the quick delete time span.
        Tab initialTab = firstPage.loadedTabElement.value();
        runOnUiThreadBlocking(
                () -> {
                    TabTestUtils.setLastNavigationCommittedTimestampMillis(
                            initialTab, System.currentTimeMillis() - FIFTEEN_MINUTES_IN_MS);
                });

        // Open second tab for tests.
        mSecondPage = firstPage.openFakeLinkToWebPage("about:blank");
        mProfile = mCtaTestRule.getActivity().getCurrentTabModel().getProfile();
    }

    @After
    public void tearDown() {
        try {
            if (mTabSwitcher != null && mTabSwitcher.getPhase() == ConditionalState.Phase.ACTIVE) {
                QuickDeleteSnackbarFacility snackbar =
                        mTabSwitcher.getActiveFacility(QuickDeleteSnackbarFacility.class);
                if (snackbar != null) {
                    snackbar.dismissProgrammatically(/* possiblyAlreadyFulfilled= */ true);
                }
                // Return to a PageStation for InitialStateRule to reset properly.
                mTabSwitcher.openNewTab();
            }
        } finally {
            mTabSwitcher = null;
            if (mProfile != null) {
                // Clear user prefs which are shared between tests.
                ThreadUtils.runOnUiThreadBlocking(
                        () -> {
                            UserPrefs.get(mProfile).clearPref(QUICK_DELETE_EVER_USED_PREF);
                            UserPrefs.get(mProfile).clearPref(Pref.ALLOW_DELETING_BROWSER_HISTORY);
                        });
            }
        }
    }

    @Test
    @MediumTest
    public void testDefaultTimePeriodSelectedIs15Minutes() {
        QuickDeleteDialogFacility dialog = mSecondPage.openRegularTabAppMenu().clearBrowsingData();
        var option =
                (TimePeriodUtils.TimePeriodSpinnerOption)
                        dialog.spinnerElement.value().getSelectedItem();
        assertEquals(TimePeriod.LAST_15_MINUTES, option.getTimePeriod());
        dialog.clickCancel();
    }

    @Test
    @MediumTest
    public void testDelete_15Minutes() throws TimeoutException {
        HistogramWatcher histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecords(
                                QuickDeleteMetricsDelegate.HISTOGRAM_NAME,
                                QuickDeleteMetricsDelegate.QuickDeleteAction.MENU_ITEM_CLICKED,
                                QuickDeleteMetricsDelegate.QuickDeleteAction
                                        .LAST_15_MINUTES_SELECTED)
                        .build();
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    assertFalse(UserPrefs.get(mProfile).getBoolean(QUICK_DELETE_EVER_USED_PREF));
                });

        QuickDeleteDialogFacility dialog = mSecondPage.openRegularTabAppMenu().clearBrowsingData();
        histogramWatcher.assertExpected();

        // Expect histograms to be recorded when deletion is confirmed.
        histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectBooleanRecord("Privacy.QuickDelete.TabsEnabled", true)
                        .expectIntRecord(
                                QuickDeleteMetricsDelegate.HISTOGRAM_NAME,
                                QuickDeleteMetricsDelegate.QuickDeleteAction.DELETE_CLICKED)
                        .expectIntRecord(
                                "Privacy.DeleteBrowsingData.Action",
                                DeleteBrowsingDataAction.QUICK_DELETE)
                        .build();

        mTabSwitcher = dialog.confirmDelete().first;
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    assertTrue(UserPrefs.get(mProfile).getBoolean(QUICK_DELETE_EVER_USED_PREF));
                });

        histogramWatcher.assertExpected();
        assertDataTypesCleared(
                TimePeriod.LAST_15_MINUTES,
                BrowsingDataType.HISTORY,
                BrowsingDataType.SITE_DATA,
                BrowsingDataType.CACHE);
    }

    @Test
    @MediumTest
    public void testDelete_AllTime() throws TimeoutException {
        QuickDeleteDialogFacility dialog = mSecondPage.openRegularTabAppMenu().clearBrowsingData();
        dialog = dialog.setTimePeriodInSpinner(TimePeriod.ALL_TIME);
        mTabSwitcher = dialog.confirmDelete().first;
        mTabSwitcher.expectEmptyState();

        assertDataTypesCleared(
                TimePeriod.ALL_TIME,
                BrowsingDataType.HISTORY,
                BrowsingDataType.SITE_DATA,
                BrowsingDataType.CACHE);
    }

    @Test
    @MediumTest
    public void testDelete_LastHour() throws TimeoutException {
        QuickDeleteDialogFacility dialog = mSecondPage.openRegularTabAppMenu().clearBrowsingData();
        dialog = dialog.setTimePeriodInSpinner(TimePeriod.LAST_HOUR);
        mTabSwitcher = dialog.confirmDelete().first;
        mTabSwitcher.expectEmptyState();

        assertDataTypesCleared(
                TimePeriod.LAST_HOUR,
                BrowsingDataType.HISTORY,
                BrowsingDataType.SITE_DATA,
                BrowsingDataType.CACHE);
    }

    @Test
    @MediumTest
    public void testCancel() {
        QuickDeleteDialogFacility dialog = mSecondPage.openRegularTabAppMenu().clearBrowsingData();

        HistogramWatcher histogramWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        QuickDeleteMetricsDelegate.HISTOGRAM_NAME,
                        QuickDeleteMetricsDelegate.QuickDeleteAction.CANCEL_CLICKED);
        int startingCount = mCallbackHelper.getCallCount();

        dialog.clickCancel();

        histogramWatcher.assertExpected();
        // Assert BrowsingDataBridgeJni.clearBrowsingData() was not called.
        assertEquals(startingCount, mCallbackHelper.getCallCount());
    }

    @Test
    @MediumTest
    public void testBackButton() {
        QuickDeleteDialogFacility dialog = mSecondPage.openRegularTabAppMenu().clearBrowsingData();

        HistogramWatcher histogramWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        QuickDeleteMetricsDelegate.HISTOGRAM_NAME,
                        QuickDeleteMetricsDelegate.QuickDeleteAction.DIALOG_DISMISSED_IMPLICITLY);
        int startingCount = mCallbackHelper.getCallCount();

        dialog.pressBackToDismiss();

        histogramWatcher.assertExpected();
        // Assert BrowsingDataBridgeJni.clearBrowsingData() was not called.
        assertEquals(startingCount, mCallbackHelper.getCallCount());
    }

    @Test
    @MediumTest
    public void testMoreOptions_OpensClearBrowsingData() {
        Tab secondTab = mSecondPage.loadedTabElement.value();
        QuickDeleteDialogFacility dialog = mSecondPage.openRegularTabAppMenu().clearBrowsingData();

        HistogramWatcher histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecords(
                                QuickDeleteMetricsDelegate.HISTOGRAM_NAME,
                                QuickDeleteMetricsDelegate.QuickDeleteAction.MORE_OPTIONS_CLICKED,
                                QuickDeleteMetricsDelegate.QuickDeleteAction
                                        .DIALOG_DISMISSED_IMPLICITLY)
                        .build();

        SettingsFacility<ClearBrowsingDataFragment> clearBrowsingDataSettings =
                dialog.clickMoreOptions();

        histogramWatcher.assertExpected();
        TransitAsserts.assertFinalDestination(
                clearBrowsingDataSettings.getHostStation(), clearBrowsingDataSettings);

        // Return to a PageStation for InitialStateRule to reset properly.
        clearBrowsingDataSettings
                .closeTo()
                .arriveAt(WebPageStation.newBuilder().withTabAlreadySelected(secondTab).build());
    }

    @Test
    @MediumTest
    @Restriction(Restriction.RESTRICTION_TYPE_INTERNET)
    public void testTabsNotClosed_WithMultiInstance() {
        MultiWindowUtils.setInstanceCountForTesting(3);
        HistogramWatcher histogramWatcher =
                HistogramWatcher.newSingleRecordWatcher("Privacy.QuickDelete.TabsEnabled", false);

        WebPageStation realPage =
                mSecondPage.loadPageProgrammatically(
                        "https://www.google.com/", WebPageStation.newBuilder());
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    assertEquals(1, realPage.getTabModel().getCount());
                });

        QuickDeleteDialogFacility dialog = realPage.openRegularTabAppMenu().clearBrowsingData();
        mTabSwitcher = dialog.confirmDelete().first;

        assertEquals(1, realPage.getTabModel().getCount());
        histogramWatcher.assertExpected();
    }

    @Test
    @LargeTest
    @Feature("Multi-Profile")
    @MinAndroidSdkLevel(
            value = VERSION_CODES.S,
            reason = "Multi-instance singleInstancePerTask requires API 31+")
    @Restriction(DeviceRestriction.RESTRICTION_TYPE_NON_AUTO)
    @EnableFeatures(ChromeFeatureList.ANDROID_MULTIPROFILE)
    @DisabledTest(
            message = "crbug.com/590138463: Tab closing disabled when other profile has window.")
    public void testTabsClosed_WithOtherProfileWindowOpen() {
        RegularNewTabPageStation secondWindow =
                mSecondPage.openNewWindowInNewProfileFast("Secondary");
        CriteriaHelper.pollUiThread(
                () ->
                        secondWindow.getActivity().getWindow().getDecorView().hasWindowFocus()
                                && !mSecondPage
                                        .getActivity()
                                        .getWindow()
                                        .getDecorView()
                                        .hasWindowFocus());
        mSecondPage.bringWindowToFront();
        HistogramWatcher histogramWatcher =
                HistogramWatcher.newSingleRecordWatcher("Privacy.QuickDelete.TabsEnabled", true);

        QuickDeleteDialogFacility dialog = mSecondPage.openRegularTabAppMenu().clearBrowsingData();
        mTabSwitcher = dialog.confirmDelete().first;

        runOnUiThreadBlocking(
                () -> {
                    assertEquals(1, mTabSwitcher.getTabModel().getCount());
                    assertEquals(1, secondWindow.getTabModel().getCount());
                });
        histogramWatcher.assertExpected();
    }

    @Test
    @MediumTest
    public void testDelete_HistoryDeletionDisabledByPolicy() throws TimeoutException {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    UserPrefs.get(mProfile).setBoolean(Pref.ALLOW_DELETING_BROWSER_HISTORY, false);
                });

        QuickDeleteDialogFacility dialog = mSecondPage.openRegularTabAppMenu().clearBrowsingData();
        mTabSwitcher = dialog.confirmDelete().first;

        // Verify that HISTORY is NOT in the cleared types.
        assertDataTypesCleared(
                TimePeriod.LAST_15_MINUTES, BrowsingDataType.SITE_DATA, BrowsingDataType.CACHE);
    }

    private void assertDataTypesCleared(@TimePeriod int timePeriod, int... types)
            throws TimeoutException {
        mCallbackHelper.waitForOnly(
                "BrowsingDataBridgeJni.clearBrowsingData() not called as expected.");

        verify(mBrowsingDataBridgeMock)
                .clearBrowsingData(any(), any(), eq(types), eq(timePeriod), any(), any());
    }
}
