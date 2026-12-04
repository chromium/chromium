// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.reader_mode;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;
import static org.mockito.Mockito.any;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;
import static org.robolectric.Shadows.shadowOf;

import android.content.Context;
import android.os.Looper;
import android.view.ContextThemeWrapper;

import org.junit.Assert;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;

import org.chromium.base.ContextUtils;
import org.chromium.base.UnownedUserDataHost;
import org.chromium.base.UserDataHost;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.SettableMonotonicObservableSupplier;
import org.chromium.base.supplier.SettableNullableObservableSupplier;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.RobolectricUtil;
import org.chromium.base.test.util.CallbackHelper;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.reader_mode.ReaderModeManager.EntryPoint;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.toolbar.optional_button.ButtonData;
import org.chromium.chrome.browser.toolbar.optional_button.ButtonDataProvider;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetControllerFactory;
import org.chromium.components.browser_ui.bottomsheet.ManagedBottomSheetController;
import org.chromium.components.web_distiller.core.DistilledPagePrefs;
import org.chromium.components.web_distiller.core.WebDistillerService;
import org.chromium.components.web_distiller.core.WebDistillerUrlUtilsJni;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.ui.modaldialog.ModalDialogManager;
import org.chromium.url.GURL;

import java.util.concurrent.TimeUnit;

/** This class tests the behavior of the {@link ReaderModeToolbarButtonController}. */
@RunWith(BaseRobolectricTestRunner.class)
public class ReaderModeToolbarButtonControllerTest {
    @Rule public final MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private Tab mMockTab;
    @Mock private WindowAndroid mWindowAndroid;
    @Mock private ReaderModeManager mMockReaderModeManager;
    @Mock private ModalDialogManager mMockModalDialogManager;
    @Mock private WebDistillerUrlUtilsJni mWebDistillerUrlUtilsJni;
    @Mock private Profile mProfile;
    @Mock private Profile mOtherProfile;
    @Mock private WebDistillerService mWebDistillerService;
    @Mock private ReaderModeServiceFactoryJni mReaderModeServiceFactoryJni;
    @Mock private DistilledPagePrefs mDistilledPagePrefs;
    @Mock private ManagedBottomSheetController mBottomSheetController;
    @Mock private ReaderModeActionRateLimiter mReaderModeActionRateLimiter;
    @Mock private ReaderModeIphController mReaderModeIphController;

    private final SettableNullableObservableSupplier<Tab> mActivityTabSupplier =
            ObservableSuppliers.createNullable();

    private final SettableMonotonicObservableSupplier<ReaderModeIphController>
            mReaderModeIphControllerSupplier = ObservableSuppliers.createMonotonic();
    private final SettableMonotonicObservableSupplier<Profile> mProfileSupplier =
            ObservableSuppliers.createMonotonic();

    private UserDataHost mUserDataHost;
    private UnownedUserDataHost mUnownedUserDataHost;
    private Context mContext;

    @Before
    public void setUp() throws Exception {
        mUserDataHost = new UserDataHost();
        mUnownedUserDataHost = new UnownedUserDataHost();

        mContext =
                new ContextThemeWrapper(
                        ContextUtils.getApplicationContext(), R.style.Theme_BrowserUI_DayNight);
        mActivityTabSupplier.set(mMockTab);

        ReaderModeActionRateLimiter.setInstanceForTesting(mReaderModeActionRateLimiter);
        when(mWindowAndroid.getUnownedUserDataHost()).thenReturn(mUnownedUserDataHost);
        BottomSheetControllerFactory.attach(mWindowAndroid, mBottomSheetController);
        when(mMockTab.getWindowAndroid()).thenReturn(mWindowAndroid);
        when(mMockTab.getProfile()).thenReturn(mProfile);
        when(mProfile.getOriginalProfile()).thenReturn(mProfile);
        when(mMockTab.getContext()).thenReturn(mContext);
        when(mMockTab.getUserDataHost()).thenReturn(mUserDataHost);
        mUserDataHost.setUserData(ReaderModeManager.USER_DATA_KEY, mMockReaderModeManager);
        mReaderModeIphControllerSupplier.set(mReaderModeIphController);

        when(mWebDistillerService.getDistilledPagePrefs()).thenReturn(mDistilledPagePrefs);
        when(mReaderModeServiceFactoryJni.getForProfile(any())).thenReturn(mWebDistillerService);
        ReaderModeServiceFactoryJni.setInstanceForTesting(mReaderModeServiceFactoryJni);
        WebDistillerUrlUtilsJni.setInstanceForTesting(mWebDistillerUrlUtilsJni);
    }

    private ReaderModeToolbarButtonController createController() {
        return new ReaderModeToolbarButtonController(
                mContext,
                mActivityTabSupplier,
                mMockModalDialogManager,
                mProfileSupplier,
                mReaderModeIphControllerSupplier);
    }

    @Test
    public void testButtonClickNonDistilledPage_EnablesReaderMode() {
        ReaderModeToolbarButtonController controller = createController();

        ButtonData readerModeButton = controller.get(mMockTab);
        readerModeButton.getButtonSpec().getOnClickListener().onClick(null);
        verify(mReaderModeActionRateLimiter).onActionClicked();
        verify(mMockReaderModeManager).activateReaderMode(EntryPoint.TOOLBAR_BUTTON);
    }

    @Test
    public void testObservesRateLimiterForProfile() {
        mProfileSupplier.set(mProfile);
        ReaderModeToolbarButtonController controller = createController();
        controller.onFinishNativeInitialization();
        verify(mReaderModeActionRateLimiter).addObserver(controller);

        // Later profile changes (e.g. switching to incognito) don't add the observer again.
        mProfileSupplier.set(mOtherProfile);
        verify(mReaderModeActionRateLimiter).addObserver(controller);

        controller.destroy();
        verify(mReaderModeActionRateLimiter).removeObserver(controller);
    }

    @Test
    public void testObservesRateLimiterWhenProfileArrivesLater() {
        ReaderModeToolbarButtonController controller = createController();
        controller.onFinishNativeInitialization();
        verify(mReaderModeActionRateLimiter, never()).addObserver(any());

        mProfileSupplier.set(mProfile);
        verify(mReaderModeActionRateLimiter).addObserver(controller);

        controller.destroy();
        verify(mReaderModeActionRateLimiter).removeObserver(controller);
    }

    @Test
    public void testDestroyBeforeProfileArrives() {
        ReaderModeToolbarButtonController controller = createController();
        controller.onFinishNativeInitialization();
        controller.destroy();

        mProfileSupplier.set(mProfile);
        verify(mReaderModeActionRateLimiter, never()).addObserver(any());
    }

    @Test
    public void testButtonClickDistilledPage_HidesReaderMode() {
        ReaderModeToolbarButtonController controller = createController();

        when(mMockTab.getUrl()).thenReturn(new GURL("chrome-distiller://test"));
        when(mWebDistillerUrlUtilsJni.isDistilledPage(any())).thenReturn(true);

        ButtonData readerModeButton = controller.get(mMockTab);
        readerModeButton.getButtonSpec().getOnClickListener().onClick(null);

        verify(mMockReaderModeManager).hideReaderMode();
    }

    @Test
    public void buttonSpecChangesWhenInReaderMode() {
        ReaderModeToolbarButtonController controller = createController();
        assertEquals(
                R.string.reader_mode_cpa_button_text,
                controller.getButtonDataForTesting().getButtonSpec().getActionChipLabelResId());
        assertEquals(
                R.string.show_reading_mode_text,
                controller.getButtonDataForTesting().getButtonSpec().getHoverTooltipTextId());

        // Simulate the url changing to reader mode, and verify that the button was swapped.
        when(mMockTab.getUrl()).thenReturn(new GURL("chrome-distiller://test"));
        when(mWebDistillerUrlUtilsJni.isDistilledPage(any())).thenReturn(true);
        controller.getTabSupplierObserverForTesting().onUrlUpdated(mMockTab);
        assertEquals(
                "Hide Reading mode",
                controller.getButtonDataForTesting().getButtonSpec().getContentDescription());
        assertEquals(
                R.string.hide_reading_mode_text,
                controller.getButtonDataForTesting().getButtonSpec().getHoverTooltipTextId());
        assertTrue(controller.getButtonDataForTesting().getButtonSpec().isChecked());

        // Simulate the url changing to something else, and verify that the button was swapped back.
        when(mMockTab.getUrl()).thenReturn(new GURL("http://test.com"));
        when(mWebDistillerUrlUtilsJni.isDistilledPage(any())).thenReturn(false);
        controller.getTabSupplierObserverForTesting().onUrlUpdated(mMockTab);
        assertEquals(
                R.string.reader_mode_cpa_button_text,
                controller.getButtonDataForTesting().getButtonSpec().getActionChipLabelResId());

        // Flip it back
        when(mMockTab.getUrl()).thenReturn(new GURL("chrome-distiller://test"));
        when(mWebDistillerUrlUtilsJni.isDistilledPage(any())).thenReturn(true);
        controller.getTabSupplierObserverForTesting().onUrlUpdated(mMockTab);
        assertEquals(
                "Hide Reading mode",
                controller.getButtonDataForTesting().getButtonSpec().getContentDescription());

        // Now do the same thing with a null tab.
        mActivityTabSupplier.set(null);
        controller.getTabSupplierObserverForTesting().onUrlUpdated(null);
        assertEquals(
                R.string.reader_mode_cpa_button_text,
                controller.getButtonDataForTesting().getButtonSpec().getActionChipLabelResId());
    }

    @Test
    public void testReaderModeButton_timesOut() throws Exception {
        ReaderModeToolbarButtonController controller = createController();

        when(mMockTab.getUrl()).thenReturn(new GURL("chrome-distiller://test"));
        when(mWebDistillerUrlUtilsJni.isDistilledPage(any())).thenReturn(true);
        controller.getTabSupplierObserverForTesting().onUrlUpdated(mMockTab);
        assertTrue(controller.shouldShowButton(mMockTab));

        RobolectricUtil.runAllBackgroundAndUi();

        CallbackHelper callbackHelper = new CallbackHelper();
        ButtonDataProvider.ButtonDataObserver observer =
                new ButtonDataProvider.ButtonDataObserver() {
                    @Override
                    public void buttonDataChanged(boolean canShowHint) {
                        Assert.assertFalse(canShowHint);
                        callbackHelper.notifyCalled();
                        controller.removeObserver(this);
                    }
                };
        controller.addObserver(observer);

        HistogramWatcher watcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                ReaderModeMetrics
                                        .READER_MODE_CONTEXTUAL_PAGE_ACTION_EVENT_HISTOGRAM,
                                ReaderModeMetrics.ReaderModeContextualPageActionEvent.TIME_OUT)
                        .build();

        // Simulate the button being shown, and verify that the button is hidden after a delay.
        controller.onActionShown();
        shadowOf(Looper.getMainLooper())
                .idleFor(
                        ReaderModeToolbarButtonController.HIDE_CPA_DELAY_MS, TimeUnit.MILLISECONDS);
        assertEquals(1, callbackHelper.getCallCount());
        assertFalse(controller.shouldShowButton(mMockTab));

        watcher.assertExpected();
    }

    @Test
    public void testExitFromDistilledPage_suppressesButton() {
        ReaderModeToolbarButtonController controller = createController();
        when(mWebDistillerUrlUtilsJni.isDistilledPage("chrome-distiller://test")).thenReturn(true);
        when(mWebDistillerUrlUtilsJni.isDistilledPage("chrome-distiller://test/")).thenReturn(true);
        when(mWebDistillerUrlUtilsJni.isDistilledPage("http://test.com")).thenReturn(false);
        when(mWebDistillerUrlUtilsJni.isDistilledPage("http://test.com/")).thenReturn(false);
        when(mWebDistillerUrlUtilsJni.getOriginalUrlFromDistillerUrl(any()))
                .thenReturn(new GURL("http://test.com"));

        when(mMockTab.getUrl()).thenReturn(new GURL("http://test.com"));
        controller.getTabSupplierObserverForTesting().onUrlUpdated(mMockTab);
        assertTrue(controller.shouldShowButton(mMockTab));

        when(mMockTab.getUrl()).thenReturn(new GURL("chrome-distiller://test"));
        controller.getTabSupplierObserverForTesting().onUrlUpdated(mMockTab);
        assertTrue(controller.shouldShowButton(mMockTab));
        assertEquals(
                "Hide Reading mode",
                controller.getButtonDataForTesting().getButtonSpec().getContentDescription());

        when(mMockTab.getUrl()).thenReturn(new GURL("http://test.com"));
        controller.getTabSupplierObserverForTesting().onUrlUpdated(mMockTab);
        assertFalse(controller.shouldShowButton(mMockTab));
    }

    @Test
    public void testExitFromDistilledPage_navigatingToDifferentUrl_doesNotSuppressButton() {
        ReaderModeToolbarButtonController controller = createController();
        when(mWebDistillerUrlUtilsJni.isDistilledPage("chrome-distiller://test")).thenReturn(true);
        when(mWebDistillerUrlUtilsJni.isDistilledPage("chrome-distiller://test/")).thenReturn(true);
        when(mWebDistillerUrlUtilsJni.isDistilledPage("http://test.com")).thenReturn(false);
        when(mWebDistillerUrlUtilsJni.isDistilledPage("http://test.com/")).thenReturn(false);
        when(mWebDistillerUrlUtilsJni.isDistilledPage("http://other.com")).thenReturn(false);
        when(mWebDistillerUrlUtilsJni.getOriginalUrlFromDistillerUrl(any()))
                .thenReturn(new GURL("http://test.com"));

        when(mMockTab.getUrl()).thenReturn(new GURL("http://test.com"));
        controller.getTabSupplierObserverForTesting().onUrlUpdated(mMockTab);
        assertTrue(controller.shouldShowButton(mMockTab));

        when(mMockTab.getUrl()).thenReturn(new GURL("chrome-distiller://test"));
        controller.getTabSupplierObserverForTesting().onUrlUpdated(mMockTab);
        assertTrue(controller.shouldShowButton(mMockTab));

        when(mMockTab.getUrl()).thenReturn(new GURL("http://other.com"));
        controller.getTabSupplierObserverForTesting().onUrlUpdated(mMockTab);
        assertTrue(controller.shouldShowButton(mMockTab));
    }
}
