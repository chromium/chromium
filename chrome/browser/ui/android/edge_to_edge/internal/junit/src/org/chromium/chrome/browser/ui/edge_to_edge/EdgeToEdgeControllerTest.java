// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.ui.edge_to_edge;

import static android.view.Display.INVALID_DISPLAY;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotEquals;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyBoolean;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.atLeastOnce;
import static org.mockito.Mockito.clearInvocations;
import static org.mockito.Mockito.doAnswer;
import static org.mockito.Mockito.doNothing;
import static org.mockito.Mockito.doReturn;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;
import static org.mockito.hamcrest.MockitoHamcrest.intThat;

import android.annotation.SuppressLint;
import android.app.Activity;
import android.graphics.Bitmap;
import android.graphics.Color;
import android.graphics.Matrix;
import android.graphics.Point;
import android.os.Build.VERSION_CODES;
import android.view.View;
import android.view.Window;
import android.view.WindowInsets;

import androidx.appcompat.app.AppCompatActivity;
import androidx.core.graphics.Insets;
import androidx.core.view.WindowInsetsCompat;

import org.hamcrest.Matchers;
import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.Captor;
import org.mockito.Mock;
import org.mockito.Mockito;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.Robolectric;
import org.robolectric.annotation.Config;
import org.robolectric.shadows.ShadowBuild;
import org.robolectric.shadows.ShadowLooper;

import org.chromium.base.ContextUtils;
import org.chromium.base.DeviceInfo;
import org.chromium.base.UserDataHost;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.OneshotSupplier;
import org.chromium.base.supplier.OneshotSupplierImpl;
import org.chromium.base.supplier.SettableMonotonicObservableSupplier;
import org.chromium.base.supplier.SettableNullableObservableSupplier;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.blink.mojom.ViewportFit;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.browser_controls.BrowserControlsStateProvider;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.fullscreen.FullscreenManager;
import org.chromium.chrome.browser.fullscreen.FullscreenOptions;
import org.chromium.chrome.browser.layouts.LayoutManager;
import org.chromium.chrome.browser.layouts.LayoutType;
import org.chromium.chrome.browser.ntp_customization.NtpCustomizationConfigManager;
import org.chromium.chrome.browser.ntp_customization.NtpCustomizationUtils;
import org.chromium.chrome.browser.ntp_customization.NtpCustomizationUtils.NtpBackgroundType;
import org.chromium.chrome.browser.ntp_customization.theme.chrome_colors.NtpThemeColorFromHexInfo;
import org.chromium.chrome.browser.ntp_customization.theme.upload_image.BackgroundImageInfo;
import org.chromium.chrome.browser.ntp_customization.theme_sync.data.NtpBackgroundDataCustomizedColor;
import org.chromium.chrome.browser.ntp_customization.theme_sync.data.PlatformType;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabObserver;
import org.chromium.chrome.browser.ui.edge_to_edge.EdgeToEdgeControllerImpl.ConsumeInset;
import org.chromium.chrome.browser.ui.edge_to_edge.EdgeToEdgeUtils.IneligibilityReason;
import org.chromium.chrome.browser.ui.edge_to_edge.EdgeToEdgeUtils.SupportedConfigurationSwitch;
import org.chromium.chrome.browser.ui.edge_to_edge.EdgeToEdgeUtils.TopScalpPageLoadState;
import org.chromium.chrome.browser.ui.native_page.NativePage;
import org.chromium.chrome.browser.ui.side_ui.SideUiCoordinator.AnchorSide;
import org.chromium.chrome.browser.ui.side_ui.SideUiCoordinator.HeightType;
import org.chromium.chrome.browser.ui.side_ui.SideUiCoordinator.SideUiSpecs;
import org.chromium.chrome.browser.ui.side_ui.SideUiCoordinator.SideUiSpecs.SideUiSize;
import org.chromium.chrome.browser.ui.side_ui.SideUiCoordinator.UiUpdateRequest;
import org.chromium.chrome.browser.ui.side_ui.SideUiCoordinator.UiUpdateRequest.UpdateReason;
import org.chromium.chrome.browser.ui.side_ui.SideUiObserver;
import org.chromium.chrome.browser.ui.side_ui.SideUiStateProvider;
import org.chromium.components.browser_ui.display_cutout.DisplayCutoutController;
import org.chromium.content_public.browser.WebContentsObserver;
import org.chromium.content_public.browser.test.mock.MockWebContents;
import org.chromium.ui.base.DeviceFormFactor;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.ui.display.DisplayUtil;
import org.chromium.ui.edge_to_edge.EdgeToEdgeManager;
import org.chromium.ui.edge_to_edge.EdgeToEdgePadAdjuster;
import org.chromium.ui.edge_to_edge.EdgeToEdgeStateProvider;
import org.chromium.ui.edge_to_edge.EdgeToEdgeSupplier;
import org.chromium.ui.insets.InsetObserver;
import org.chromium.ui.insets.InsetObserver.WindowInsetsConsumer;
import org.chromium.ui.insets.InsetObserver.WindowInsetsConsumer.InsetConsumerSource;
import org.chromium.url.GURL;
import org.chromium.url.JUnitTestGURLs;

import java.util.Map;

/**
 * Tests the EdgeToEdgeController code. Ideally this would include {@link EdgeToEdgeController},
 * {@link EdgeToEdgeControllerFactory}, along with {@link EdgeToEdgeControllerImpl}
 */
@RunWith(BaseRobolectricTestRunner.class)
@Config(sdk = VERSION_CODES.R)
public class EdgeToEdgeControllerTest {

    private static final int TOP_INSET = 113;
    private static final int TOP_INSET_LANDSCAPE = 98;
    private static final int BOTTOM_INSET = 59;
    private static final int BOTTOM_INSET_LANDSCAPE = 54;
    private static final int BOTTOM_KEYBOARD_INSET = 150;
    private static final int GESTURE_SWIPE_INSET = 45;
    private static final Insets NAVIGATION_BAR_INSETS = Insets.of(0, 0, 0, BOTTOM_INSET);
    private static final Insets STATUS_BAR_INSETS = Insets.of(0, TOP_INSET, 0, 0);
    private static final Insets SYSTEM_GESTURE_INSETS_FOR_GESTURE_NAV =
            Insets.of(GESTURE_SWIPE_INSET, TOP_INSET, GESTURE_SWIPE_INSET, BOTTOM_INSET);
    private static final Insets MANDATORY_SYSTEM_GESTURE_INSETS =
            Insets.of(0, TOP_INSET, 0, BOTTOM_INSET);

    private static final Insets SYSTEM_INSETS = Insets.of(0, TOP_INSET, 0, BOTTOM_INSET);
    private static final Insets SYSTEM_INSETS_LANDSCAPE =
            Insets.of(0, TOP_INSET_LANDSCAPE, 0, BOTTOM_INSET_LANDSCAPE);
    private static final Insets IME_INSETS_NO_KEYBOARD = Insets.of(0, 0, 0, 0);
    private static final Insets IME_INSETS_KEYBOARD = Insets.of(0, 0, 0, BOTTOM_KEYBOARD_INSET);
    private static final int EDGE_TO_EDGE_STATUS_TOKEN = 12345;
    private static final String EDGE_TO_EDGE_TOP_INSET_REFACTOR_ONLY =
            ChromeFeatureList.EDGE_TO_EDGE_TOP_INSET + ":enable_top_edge_to_edge/false";
    private static final String EDGE_TO_EDGE_TOP_INSET_WITH_TOP_E2E =
            ChromeFeatureList.EDGE_TO_EDGE_TOP_INSET + ":enable_top_edge_to_edge/true";
    private static final Insets SIDE_DISPLAY_CUTOUT = Insets.of(40, 0, 50, 0);
    private static final int SIDE_UI_WIDTH = 300;

    private static final WindowInsetsCompat SYSTEM_BARS_WINDOW_INSETS =
            new WindowInsetsCompat.Builder()
                    .setInsets(WindowInsetsCompat.Type.statusBars(), STATUS_BAR_INSETS)
                    .setInsets(WindowInsetsCompat.Type.navigationBars(), NAVIGATION_BAR_INSETS)
                    .setInsets(WindowInsetsCompat.Type.systemBars(), SYSTEM_INSETS)
                    .setInsets(WindowInsetsCompat.Type.ime(), IME_INSETS_NO_KEYBOARD)
                    .setInsets(
                            WindowInsetsCompat.Type.systemGestures(),
                            SYSTEM_GESTURE_INSETS_FOR_GESTURE_NAV)
                    .setInsets(
                            WindowInsetsCompat.Type.mandatorySystemGestures(),
                            MANDATORY_SYSTEM_GESTURE_INSETS)
                    .build();

    private static final WindowInsetsCompat GESTURE_NAV_INSETS_MISSING_NAVBAR =
            new WindowInsetsCompat.Builder()
                    .setInsets(WindowInsetsCompat.Type.statusBars(), STATUS_BAR_INSETS)
                    .setInsets(WindowInsetsCompat.Type.navigationBars(), Insets.NONE)
                    .setInsets(WindowInsetsCompat.Type.systemBars(), STATUS_BAR_INSETS)
                    .setInsets(WindowInsetsCompat.Type.ime(), IME_INSETS_NO_KEYBOARD)
                    .setInsets(
                            WindowInsetsCompat.Type.systemGestures(),
                            SYSTEM_GESTURE_INSETS_FOR_GESTURE_NAV)
                    .setInsets(
                            WindowInsetsCompat.Type.mandatorySystemGestures(),
                            MANDATORY_SYSTEM_GESTURE_INSETS)
                    .build();

    private static final WindowInsetsCompat GESTURE_NAV_INSETS_MISSING_ALL_BOTTOM_INSETS =
            new WindowInsetsCompat.Builder()
                    .setInsets(WindowInsetsCompat.Type.statusBars(), STATUS_BAR_INSETS)
                    .setInsets(WindowInsetsCompat.Type.navigationBars(), Insets.NONE)
                    .setInsets(WindowInsetsCompat.Type.systemBars(), STATUS_BAR_INSETS)
                    .setInsets(WindowInsetsCompat.Type.ime(), IME_INSETS_NO_KEYBOARD)
                    .setInsets(
                            WindowInsetsCompat.Type.systemGestures(),
                            Insets.of(GESTURE_SWIPE_INSET, TOP_INSET, GESTURE_SWIPE_INSET, 0))
                    .setInsets(WindowInsetsCompat.Type.mandatorySystemGestures(), STATUS_BAR_INSETS)
                    .build();

    private static final WindowInsetsCompat SYSTEM_BARS_WINDOW_INSETS_WITH_KEYBOARD =
            new WindowInsetsCompat.Builder()
                    .setInsets(WindowInsetsCompat.Type.navigationBars(), NAVIGATION_BAR_INSETS)
                    .setInsets(WindowInsetsCompat.Type.statusBars(), STATUS_BAR_INSETS)
                    .setInsets(WindowInsetsCompat.Type.systemBars(), SYSTEM_INSETS)
                    .setInsets(WindowInsetsCompat.Type.ime(), IME_INSETS_KEYBOARD)
                    .setInsets(
                            WindowInsetsCompat.Type.systemGestures(),
                            SYSTEM_GESTURE_INSETS_FOR_GESTURE_NAV)
                    .setInsets(
                            WindowInsetsCompat.Type.mandatorySystemGestures(),
                            MANDATORY_SYSTEM_GESTURE_INSETS)
                    .build();

    private static final WindowInsetsCompat SYSTEM_BARS_TOP_INSETS_ONLY =
            new WindowInsetsCompat.Builder()
                    .setInsets(WindowInsetsCompat.Type.statusBars(), STATUS_BAR_INSETS)
                    .setInsets(WindowInsetsCompat.Type.systemBars(), STATUS_BAR_INSETS)
                    .build();

    private static final WindowInsetsCompat SYSTEM_BARS_WITH_TAPPABLE_NAVBAR =
            new WindowInsetsCompat.Builder()
                    .setInsets(WindowInsetsCompat.Type.statusBars(), STATUS_BAR_INSETS)
                    .setInsets(WindowInsetsCompat.Type.navigationBars(), NAVIGATION_BAR_INSETS)
                    .setInsets(WindowInsetsCompat.Type.systemBars(), SYSTEM_INSETS)
                    .setInsets(WindowInsetsCompat.Type.tappableElement(), NAVIGATION_BAR_INSETS)
                    .setInsets(
                            WindowInsetsCompat.Type.systemGestures(),
                            MANDATORY_SYSTEM_GESTURE_INSETS)
                    .setInsets(
                            WindowInsetsCompat.Type.mandatorySystemGestures(),
                            MANDATORY_SYSTEM_GESTURE_INSETS)
                    .build();

    private static final WindowInsetsCompat SYSTEM_BARS_WITH_TAPPABLE_MISSING_NAVBAR =
            new WindowInsetsCompat.Builder()
                    .setInsets(WindowInsetsCompat.Type.statusBars(), STATUS_BAR_INSETS)
                    .setInsets(WindowInsetsCompat.Type.navigationBars(), Insets.NONE)
                    .setInsets(WindowInsetsCompat.Type.systemBars(), STATUS_BAR_INSETS)
                    .setInsets(WindowInsetsCompat.Type.tappableElement(), NAVIGATION_BAR_INSETS)
                    .setInsets(
                            WindowInsetsCompat.Type.systemGestures(),
                            MANDATORY_SYSTEM_GESTURE_INSETS)
                    .setInsets(
                            WindowInsetsCompat.Type.mandatorySystemGestures(),
                            MANDATORY_SYSTEM_GESTURE_INSETS)
                    .build();

    private static final WindowInsetsCompat SYSTEM_BARS_NEITHER_TAPPABLE_NOR_GESTURE_NAV =
            new WindowInsetsCompat.Builder()
                    .setInsets(WindowInsetsCompat.Type.statusBars(), STATUS_BAR_INSETS)
                    .setInsets(WindowInsetsCompat.Type.navigationBars(), NAVIGATION_BAR_INSETS)
                    .setInsets(WindowInsetsCompat.Type.systemBars(), SYSTEM_INSETS)
                    .setInsets(WindowInsetsCompat.Type.tappableElement(), Insets.NONE)
                    .setInsets(
                            WindowInsetsCompat.Type.systemGestures(),
                            MANDATORY_SYSTEM_GESTURE_INSETS)
                    .setInsets(
                            WindowInsetsCompat.Type.mandatorySystemGestures(),
                            MANDATORY_SYSTEM_GESTURE_INSETS)
                    .build();

    private Activity mActivity;
    private EdgeToEdgeControllerImpl mEdgeToEdgeControllerImpl;

    private final SettableNullableObservableSupplier<Tab> mTabProvider =
            ObservableSuppliers.createNullable();
    private final SettableMonotonicObservableSupplier<LayoutManager> mLayoutManagerSupplier =
            ObservableSuppliers.createMonotonic();

    private final UserDataHost mTabDataHost = new UserDataHost();

    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private WindowAndroid mWindowAndroid;
    @Mock private InsetObserver mInsetObserver;
    @Mock private Tab mTab;
    @Mock private NativePage mKeyNativePage;

    @Mock private MockWebContents mWebContents;

    @Mock private EdgeToEdgeOSWrapper mOsWrapper;
    @Mock private EdgeToEdgeStateProvider mEdgeToEdgeStateProvider;
    @Mock private EdgeToEdgeManager mEdgeToEdgeManager;
    @Mock private EdgeToEdgeSupplier.ChangeObserver mChangeObserver;

    @Captor private ArgumentCaptor<WindowInsetsConsumer> mWindowInsetsListenerCaptor;

    @Captor private ArgumentCaptor<TabObserver> mTabObserverArgumentCaptor;

    @Mock private BrowserControlsStateProvider mBrowserControlsStateProvider;
    @Mock private LayoutManager mLayoutManager;
    @Mock private FullscreenManager mFullscreenManager;
    @Mock private TopInsetProvider.Observer mTopInsetObserver;
    @Mock private SideUiStateProvider mSideUiStateProvider;
    @Mock private DisplayCutoutController.Delegate mDisplayCutoutDelegate;

    @Captor private ArgumentCaptor<SideUiObserver> mSideUiObserverCaptor;

    private final View mView = new View(ContextUtils.getApplicationContext());

    @Before
    public void setUp() {
        when(mWindowAndroid.getInsetObserver()).thenReturn(mInsetObserver);
        when(mInsetObserver.getLastRawWindowInsets()).thenReturn(SYSTEM_BARS_WINDOW_INSETS);
        doAnswer(
                        (inv) -> {
                            mWindowInsetsListenerCaptor
                                    .getValue()
                                    .onApplyWindowInsets(mView, SYSTEM_BARS_WINDOW_INSETS);
                            return null;
                        })
                .when(mInsetObserver)
                .retriggerOnApplyWindowInsets();

        mActivity = Robolectric.buildActivity(AppCompatActivity.class).setup().get();
        mLayoutManagerSupplier.set(mLayoutManager);

        doNothing().when(mTab).addObserver(any());
        when(mTab.getUserDataHost()).thenReturn(mTabDataHost);
        when(mTab.getWebContents()).thenReturn(mWebContents);
        when(mKeyNativePage.supportsEdgeToEdgeOnBottom()).thenReturn(true);

        doReturn(EDGE_TO_EDGE_STATUS_TOKEN).when(mEdgeToEdgeStateProvider).acquireEdgeToEdgeToken();
        doReturn(mEdgeToEdgeStateProvider).when(mEdgeToEdgeManager).getEdgeToEdgeStateProvider();
        doNothing().when(mOsWrapper).setPadding(any(), anyInt(), anyInt(), anyInt(), anyInt());
        doNothing()
                .when(mInsetObserver)
                .addInsetsConsumer(
                        mWindowInsetsListenerCaptor.capture(),
                        eq(InsetConsumerSource.EDGE_TO_EDGE_CONTROLLER_IMPL));

        NtpCustomizationConfigManager.setInstanceForTesting(new NtpCustomizationConfigManager());

        mEdgeToEdgeControllerImpl =
                new EdgeToEdgeControllerImpl(
                        mActivity,
                        mWindowAndroid,
                        mTabProvider,
                        mOsWrapper,
                        mEdgeToEdgeManager,
                        mBrowserControlsStateProvider,
                        mLayoutManagerSupplier,
                        mFullscreenManager,
                        /* sideUiStateProviderSupplier= */ null);
        verify(mEdgeToEdgeStateProvider, times(1)).acquireEdgeToEdgeToken();
        verify(mInsetObserver, times(1))
                .addInsetsConsumer(any(), eq(InsetConsumerSource.EDGE_TO_EDGE_CONTROLLER_IMPL));
        EdgeToEdgeUtils.setHas3ButtonNavBarForTesting(false);

        mEdgeToEdgeControllerImpl.registerObserver(mChangeObserver);
        mEdgeToEdgeControllerImpl.addObserver(mTopInsetObserver);
    }

    @After
    public void tearDown() {
        if (mEdgeToEdgeControllerImpl != null) {
            mEdgeToEdgeControllerImpl.destroy();
            mEdgeToEdgeControllerImpl = null;
        }
        NtpCustomizationConfigManager.getInstance().resetForTesting();
        NtpCustomizationUtils.resetSharedPreferenceForTesting();
    }

    @Test
    public void drawToBottomEdge_ToEdgeAndToNormal() {
        mEdgeToEdgeControllerImpl.drawToBottomEdge(true, /* changedWindowState= */ false);
        assertToEdgeExpectations();

        mEdgeToEdgeControllerImpl.drawToBottomEdge(false, /* changedWindowState= */ false);
        assertToNormalExpectations();
    }

    @Test
    public void drawToBottomEdge_UpdateWindowInsets_toNormal() {
        when(mTab.isNativePage()).thenReturn(false);
        mTabProvider.set(mTab);
        verifyInteractions(mTab);

        mEdgeToEdgeControllerImpl.setSystemInsetsForTesting(SYSTEM_INSETS);
        mEdgeToEdgeControllerImpl.drawToBottomEdge(false, /* changedWindowState= */ false);
        assertEquals(
                Insets.of(0, TOP_INSET, 0, BOTTOM_INSET),
                mEdgeToEdgeControllerImpl.getAppliedContentViewPaddingForTesting());

        mEdgeToEdgeControllerImpl.setSystemInsetsForTesting(SYSTEM_INSETS_LANDSCAPE);
        mEdgeToEdgeControllerImpl.drawToBottomEdge(false, /* changedWindowState= */ true);
        assertEquals(
                Insets.of(0, TOP_INSET_LANDSCAPE, 0, BOTTOM_INSET_LANDSCAPE),
                mEdgeToEdgeControllerImpl.getAppliedContentViewPaddingForTesting());

        mEdgeToEdgeControllerImpl.setKeyboardInsetsForTesting(IME_INSETS_KEYBOARD);
        mEdgeToEdgeControllerImpl.drawToBottomEdge(false, /* changedWindowState= */ true);
        assertEquals(
                Insets.of(0, TOP_INSET_LANDSCAPE, 0, BOTTOM_KEYBOARD_INSET),
                mEdgeToEdgeControllerImpl.getAppliedContentViewPaddingForTesting());
    }

    @Test
    public void drawToBottomEdge_UpdateWindowInsets_toEdge() {
        when(mTab.isNativePage()).thenReturn(false);
        mTabProvider.set(mTab);
        verifyInteractions(mTab);

        mEdgeToEdgeControllerImpl.setSystemInsetsForTesting(SYSTEM_INSETS);
        mEdgeToEdgeControllerImpl.drawToBottomEdge(true, /* changedWindowState= */ false);
        assertEquals(
                Insets.of(0, TOP_INSET, 0, 0),
                mEdgeToEdgeControllerImpl.getAppliedContentViewPaddingForTesting());

        mEdgeToEdgeControllerImpl.setSystemInsetsForTesting(SYSTEM_INSETS_LANDSCAPE);
        mEdgeToEdgeControllerImpl.drawToBottomEdge(true, /* changedWindowState= */ true);
        assertEquals(
                Insets.of(0, TOP_INSET_LANDSCAPE, 0, 0),
                mEdgeToEdgeControllerImpl.getAppliedContentViewPaddingForTesting());

        mEdgeToEdgeControllerImpl.setKeyboardInsetsForTesting(IME_INSETS_KEYBOARD);
        mEdgeToEdgeControllerImpl.drawToBottomEdge(true, /* changedWindowState= */ true);
        assertEquals(
                Insets.of(0, TOP_INSET_LANDSCAPE, 0, BOTTOM_KEYBOARD_INSET),
                mEdgeToEdgeControllerImpl.getAppliedContentViewPaddingForTesting());
    }

    @Test
    public void drawToBottomEdge_stylusHandwritingKeyboardInsetsEqualsNavHeight_noBottomPadding() {
        when(mTab.isNativePage()).thenReturn(false);
        mTabProvider.set(mTab);
        verifyInteractions(mTab);

        mEdgeToEdgeControllerImpl.setSystemInsetsForTesting(SYSTEM_INSETS);
        // IME bottom inset equals the navigation bar height (e.g. stylus handwriting with no soft
        // keyboard).
        mEdgeToEdgeControllerImpl.setKeyboardInsetsForTesting(NAVIGATION_BAR_INSETS);
        mEdgeToEdgeControllerImpl.drawToBottomEdge(true, /* changedWindowState= */ true);

        // When drawing to edge, bottom padding should remain 0 when keyboard inset does not exceed
        // system bottom inset.
        assertEquals(
                Insets.of(0, TOP_INSET, 0, 0),
                mEdgeToEdgeControllerImpl.getAppliedContentViewPaddingForTesting());
    }

    /** Test nothing is done when the Feature is not enabled. */
    @Test
    public void onObservingDifferentTab_default() {
        Insets initialPadding = mEdgeToEdgeControllerImpl.getAppliedContentViewPaddingForTesting();
        when(mTab.isNativePage()).thenReturn(false);
        mTabProvider.set(mTab);
        verifyInteractions(mTab);
        assertFalse(mEdgeToEdgeControllerImpl.isPageOptedIntoEdgeToEdge());
        assertNoChangeExpectations(initialPadding);
    }

    @Test
    @SuppressLint("NewApi")
    public void onObservingDifferentTab_changeToWebDisabled() {
        // First go ToEdge by invoking the changeToTabSwitcher test logic.
        mEdgeToEdgeControllerImpl.setIsOptedIntoBottomEdgeToEdgeForTesting(true);
        mEdgeToEdgeControllerImpl.setIsDrawingToBottomEdgeForTesting(true);
        mEdgeToEdgeControllerImpl.setSystemInsetsForTesting(SYSTEM_INSETS);

        // Now test that a Web page causes a transition ToNormal (when Web forcing is disabled).
        when(mTab.isNativePage()).thenReturn(false);
        mTabProvider.set(mTab);
        verifyInteractions(mTab);
        assertFalse(mEdgeToEdgeControllerImpl.isPageOptedIntoEdgeToEdge());
        assertFalse(mEdgeToEdgeControllerImpl.isDrawingToEdge());
        assertToNormalExpectations();
    }

    @Test
    public void onObservingDifferentTab_changeToWebEnabled() {
        EdgeToEdgeUtils.setAlwaysDrawWebEdgeToEdgeForTesting(true);
        when(mTab.isNativePage()).thenReturn(false);
        mTabProvider.set(mTab);
        verifyInteractions(mTab);
        assertTrue(mEdgeToEdgeControllerImpl.isPageOptedIntoEdgeToEdge());
        assertTrue(mEdgeToEdgeControllerImpl.isDrawingToEdge());
        assertToEdgeExpectations();
        assertBottomInsetForSafeArea(SYSTEM_INSETS.bottom);
    }

    @Test
    public void onObservingDifferentTab_changeToWebEnabled_SetsDecor() {
        EdgeToEdgeUtils.setAlwaysDrawWebEdgeToEdgeForTesting(true);
        when(mTab.isNativePage()).thenReturn(false);
        mTabProvider.set(mTab);
        verifyInteractions(mTab);
        assertTrue(mEdgeToEdgeControllerImpl.isPageOptedIntoEdgeToEdge());
        assertTrue(mEdgeToEdgeControllerImpl.isDrawingToEdge());
        assertToEdgeExpectations();
        assertBottomInsetForSafeArea(SYSTEM_INSETS.bottom);
    }

    @Test
    public void onObservingDifferentTab_viewportFitChanged() {
        // Start with web always-enabled.
        EdgeToEdgeUtils.setAlwaysDrawWebEdgeToEdgeForTesting(true);
        when(mLayoutManager.getActiveLayoutType()).thenReturn(LayoutType.BROWSING);
        when(mTab.isNativePage()).thenReturn(false);
        mTabProvider.set(mTab);
        verifyInteractions(mTab);
        assertTrue(mEdgeToEdgeControllerImpl.isPageOptedIntoEdgeToEdge());
        assertTrue(mEdgeToEdgeControllerImpl.isDrawingToEdge());
        assertToEdgeExpectations();
        assertBottomInsetForSafeArea(SYSTEM_INSETS.bottom);

        // Now switch the viewport-fit value of that page back and forth,
        // with web NOT always enabled. The page opt-in should switch with the viewport fit value,
        // but the page should still draw toEdge to properly show the bottom chin.
        EdgeToEdgeUtils.setAlwaysDrawWebEdgeToEdgeForTesting(false);
        mEdgeToEdgeControllerImpl.getWebContentsObserver().viewportFitChanged(ViewportFit.AUTO);
        assertFalse(mEdgeToEdgeControllerImpl.isPageOptedIntoEdgeToEdge());
        assertTrue(mEdgeToEdgeControllerImpl.isDrawingToEdge());

        mEdgeToEdgeControllerImpl.getWebContentsObserver().viewportFitChanged(ViewportFit.COVER);
        assertTrue(mEdgeToEdgeControllerImpl.isPageOptedIntoEdgeToEdge());
        assertTrue(mEdgeToEdgeControllerImpl.isDrawingToEdge());

        mEdgeToEdgeControllerImpl.getWebContentsObserver().viewportFitChanged(ViewportFit.AUTO);
        assertFalse(mEdgeToEdgeControllerImpl.isPageOptedIntoEdgeToEdge());
        assertTrue(mEdgeToEdgeControllerImpl.isDrawingToEdge());
    }

    /** Test the OSWrapper implementation without mocking it. Native ToNormal. */
    @Test
    public void onObservingDifferentTab_osWrapperImplToNormal() {
        SettableNullableObservableSupplier<Tab> liveSupplier = ObservableSuppliers.createNullable();
        EdgeToEdgeControllerImpl liveController =
                (EdgeToEdgeControllerImpl)
                        EdgeToEdgeControllerFactory.create(
                                mActivity,
                                mWindowAndroid,
                                liveSupplier,
                                mEdgeToEdgeManager,
                                mBrowserControlsStateProvider,
                                mLayoutManagerSupplier,
                                mFullscreenManager,
                                /* sideUiStateProviderSupplier= */ null);
        assertNotNull(liveController);
        liveController.setIsOptedIntoBottomEdgeToEdgeForTesting(true);
        liveController.setIsDrawingToBottomEdgeForTesting(true);
        liveController.setSystemInsetsForTesting(SYSTEM_INSETS);
        when(mTab.isNativePage()).thenReturn(false);
        liveSupplier.set(mTab);
        verifyInteractions(mTab);
        assertFalse(liveController.isPageOptedIntoEdgeToEdge());
    }

    /** Test switching to the Tab Switcher, which uses a null Tab. */
    @Test
    public void onObservingDifferentTab_nullTab() {
        mEdgeToEdgeControllerImpl.setIsOptedIntoBottomEdgeToEdgeForTesting(true);
        mEdgeToEdgeControllerImpl.setIsDrawingToBottomEdgeForTesting(true);
        mEdgeToEdgeControllerImpl.setSystemInsetsForTesting(SYSTEM_INSETS);
        mEdgeToEdgeControllerImpl.onTabSwitched(null);
        assertFalse(mEdgeToEdgeControllerImpl.isPageOptedIntoEdgeToEdge());

        // Pad the top and the bottom to keep it all normal.
        assertEquals(
                Insets.of(0, TOP_INSET, 0, BOTTOM_INSET),
                mEdgeToEdgeControllerImpl.getAppliedContentViewPaddingForTesting());
    }

    @Test
    public void onObservingDifferentTab_embeddedMediaExperience() {
        when(mTab.shouldEnableEmbeddedMediaExperience()).thenReturn(true);
        mTabProvider.set(mTab);
        verifyInteractions(mTab);
        assertToEdgeExpectations();
    }

    @Test
    public void onTabSwitched_onContentChanged() {
        // Start with a Tab with no WebContents
        when(mTab.getWebContents()).thenReturn(null);
        doNothing().when(mTab).addObserver(mTabObserverArgumentCaptor.capture());

        // When onTabSwitched is called, we capture the TabObserver created for the Tab.
        mEdgeToEdgeControllerImpl.onTabSwitched(mTab);
        TabObserver tabObserver = mTabObserverArgumentCaptor.getValue();
        assertNotNull(tabObserver);
        WebContentsObserver initialWebContentsObserver =
                mEdgeToEdgeControllerImpl.getWebContentsObserver();
        assertNull(initialWebContentsObserver);

        // Simulate the tab getting new WebContents.
        when(mTab.getWebContents()).thenReturn(mWebContents);
        tabObserver.onContentChanged(mTab);
        WebContentsObserver firstObserver = mEdgeToEdgeControllerImpl.getWebContentsObserver();
        assertNotNull(firstObserver);
    }

    @Test
    public void testNavigateFromKeyNativePageToNotOptedInWebPage() {
        Mockito.clearInvocations(mTab, mEdgeToEdgeManager);

        // Navigate to key native page, which should draw toEdge.
        when(mTab.isNativePage()).thenReturn(true);
        when(mTab.getNativePage()).thenReturn(mKeyNativePage);
        mTabProvider.set(mTab);
        assertToEdgeExpectations();

        Mockito.clearInvocations(mTab, mEdgeToEdgeManager);
        // Native to a web page that is not opted in, which should draw toNormal.
        when(mTab.isNativePage()).thenReturn(false);
        when(mTab.getNativePage()).thenReturn(null);
        mEdgeToEdgeControllerImpl.getTabObserverForTesting().onContentChanged(mTab);
        assertToNormalExpectations();
    }

    @Test
    public void testNavigateFromNotOptedInWebPageToKeyNativePage() {
        // Native to a web page that is not opted in, which should draw toNormal.
        when(mTab.isNativePage()).thenReturn(false);
        when(mTab.getNativePage()).thenReturn(null);
        mEdgeToEdgeControllerImpl.getTabObserverForTesting().onContentChanged(mTab);
        assertToNormalExpectations();

        Mockito.clearInvocations(mTab, mEdgeToEdgeManager);
        // Navigate to key native page, which should draw toEdge.
        when(mTab.isNativePage()).thenReturn(true);
        when(mTab.getNativePage()).thenReturn(mKeyNativePage);
        mTabProvider.set(mTab);
        assertToEdgeExpectations();
    }

    @Test
    public void testNavigateFromKeyNativePageToOptedInWebPage() {
        EdgeToEdgeUtils.setAlwaysDrawWebEdgeToEdgeForTesting(true);
        Mockito.clearInvocations(mTab, mEdgeToEdgeManager);

        // Navigate to key native page, which should draw toEdge.
        when(mTab.isNativePage()).thenReturn(true);
        when(mTab.getNativePage()).thenReturn(mKeyNativePage);
        mTabProvider.set(mTab);
        assertToEdgeExpectations();
        Insets toEdgePadding = mEdgeToEdgeControllerImpl.getAppliedContentViewPaddingForTesting();

        // Native to a web page that is opted in, which should draw toEdge.
        when(mTab.isNativePage()).thenReturn(false);
        when(mTab.getNativePage()).thenReturn(null);
        mEdgeToEdgeControllerImpl.getTabObserverForTesting().onContentChanged(mTab);
        assertNoChangeExpectations(toEdgePadding);
    }

    @Test
    public void testNavigateFromOptedInWebPageToKeyNativePage() {
        EdgeToEdgeUtils.setAlwaysDrawWebEdgeToEdgeForTesting(true);
        Mockito.clearInvocations(mTab, mEdgeToEdgeManager);

        // Native to a web page that is opted in, which should draw toEdge.
        when(mTab.isNativePage()).thenReturn(false);
        when(mTab.getNativePage()).thenReturn(null);
        mTabProvider.set(mTab);
        assertToEdgeExpectations();
        Insets toEdgePadding = mEdgeToEdgeControllerImpl.getAppliedContentViewPaddingForTesting();

        // Navigate to key native page, which should draw toEdge.
        when(mTab.isNativePage()).thenReturn(true);
        when(mTab.getNativePage()).thenReturn(mKeyNativePage);
        mEdgeToEdgeControllerImpl.getTabObserverForTesting().onContentChanged(mTab);
        assertNoChangeExpectations(toEdgePadding);
    }

    @Test
    public void testSwitchLayout() {
        Mockito.clearInvocations(mEdgeToEdgeManager);

        doReturn(LayoutType.HUB).when(mLayoutManager).getActiveLayoutType();
        mEdgeToEdgeControllerImpl.onStartedShowing(LayoutType.HUB);
        assertToEdgeExpectations();

        doReturn(LayoutType.BROWSING).when(mLayoutManager).getActiveLayoutType();
        mEdgeToEdgeControllerImpl.onStartedShowing(LayoutType.BROWSING);
        assertToEdgeExpectations();

        verify(mEdgeToEdgeManager, never()).setContentFitsWindowInsets(true);
    }

    @Test
    public void testLayoutManagerChanged() {
        doReturn(LayoutType.BROWSING).when(mLayoutManager).getActiveLayoutType();
        mEdgeToEdgeControllerImpl.onStartedShowing(LayoutType.BROWSING);
        assertToEdgeExpectations();
    }

    @Test
    public void switchFullscreenMode_NoStatusBarNoNavBar() {
        doReturn(true).when(mFullscreenManager).getPersistentFullscreenMode();
        mEdgeToEdgeControllerImpl.onEnterFullscreen(
                mTab, new FullscreenOptions(false, false, INVALID_DISPLAY));

        assertEquals(
                Insets.of(0, 0, 0, 0),
                mEdgeToEdgeControllerImpl.getAppliedContentViewPaddingForTesting());

        doReturn(false).when(mFullscreenManager).getPersistentFullscreenMode();
        mEdgeToEdgeControllerImpl.onExitFullscreen(mTab);
        assertToNormalExpectations();
        assertBottomInsetForSafeArea(0);
    }

    @Test
    public void isSupportedConfiguration_default() {
        assertTrue(
                "The default setup should be a supported configuration but it not!",
                EdgeToEdgeUtils.isEdgeToEdgeBottomChinSupportedByDevice(
                        Robolectric.buildActivity(AppCompatActivity.class).setup().get()));
    }

    @Test
    public void disabledWhenNotActivityNotAttached() {
        Activity activity = Robolectric.buildActivity(AppCompatActivity.class).create().get();
        assertNull(activity.getWindow().getDecorView().getRootWindowInsets());
        assertFalse(
                "The activity is not supported before its root window insets is available.",
                EdgeToEdgeUtils.isEdgeToEdgeBottomChinSupportedByDevice(activity));
    }

    @Test
    @Config(qualifiers = "xlarge")
    @DisableFeatures(ChromeFeatureList.EDGE_TO_EDGE_TABLET)
    public void disabledWhenNotPhoneAndTabletFeatureDisabled() {
        // Even these always-draw flags do not override the device abilities.
        EdgeToEdgeUtils.setAlwaysDrawWebEdgeToEdgeForTesting(true);
        // Even the always-draw flags do not override the device abilities.
        assertFalse(
                EdgeToEdgeUtils.isEdgeToEdgeBottomChinSupportedByDevice(
                        Robolectric.buildActivity(AppCompatActivity.class).setup().get()));
    }

    @Test
    @Config(qualifiers = "xlarge")
    @EnableFeatures(ChromeFeatureList.EDGE_TO_EDGE_TABLET + ":e2e_tablet_width_threshold/-1")
    public void enabledOnTabletWhenFeatureEnabled() {
        // Even these always-draw flags do not override the device abilities.
        EdgeToEdgeUtils.setAlwaysDrawWebEdgeToEdgeForTesting(true);
        // Even the always-draw flags do not override the device abilities.
        assertTrue(
                EdgeToEdgeUtils.isEdgeToEdgeBottomChinSupportedByDevice(
                        Robolectric.buildActivity(AppCompatActivity.class).setup().get()));
    }

    @Test
    public void disabledWhenNotGestureEnabled() {
        // Even these always-draw flags do not override the device abilities.
        EdgeToEdgeUtils.setAlwaysDrawWebEdgeToEdgeForTesting(true);
        // Even the always-draw flags do not override the device abilities.
        EdgeToEdgeUtils.setHas3ButtonNavBarForTesting(true);
        assertFalse(
                EdgeToEdgeUtils.isEdgeToEdgeBottomChinSupportedByDevice(
                        Robolectric.buildActivity(AppCompatActivity.class).setup().get()));
    }

    @Test
    public void supportConfigurationRecorded() {
        assertTrue(EdgeToEdgeUtils.isEdgeToEdgeBottomChinSupportedByDevice(mActivity));
        try (var watcher =
                HistogramWatcher.newBuilder()
                        .expectNoRecords("Android.EdgeToEdge.SupportedConfigurationSwitch2")
                        .build()) {
            mEdgeToEdgeControllerImpl.handleWindowInsets(mView, SYSTEM_BARS_WINDOW_INSETS);
        }
    }

    @Test
    public void supportConfigurationRecorded_supportedToUnsupported() {
        assertTrue(EdgeToEdgeUtils.isEdgeToEdgeBottomChinSupportedByDevice(mActivity));
        var watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Android.EdgeToEdge.SupportedConfigurationSwitch2",
                        SupportedConfigurationSwitch.FROM_SUPPORTED_TO_UNSUPPORTED);
        EdgeToEdgeUtils.setHas3ButtonNavBarForTesting(true);
        mEdgeToEdgeControllerImpl.handleWindowInsets(mView, SYSTEM_BARS_WINDOW_INSETS);
        watcher.assertExpected();
    }

    @Test
    @Config(qualifiers = "sw600dp")
    @EnableFeatures(ChromeFeatureList.EDGE_TO_EDGE_TABLET + ":e2e_tablet_width_threshold/-1")
    public void supportFormFactor() {
        assertTrue(DeviceFormFactor.isNonMultiDisplayContextOnTablet(mActivity));
        assertTrue(
                "e2e bottom chin should be enabled on tablet",
                EdgeToEdgeUtils.isEdgeToEdgeBottomChinSupportedByDevice(mActivity));
    }

    @Test
    @Config(qualifiers = "sw600dp")
    @DisableFeatures(ChromeFeatureList.EDGE_TO_EDGE_TABLET)
    public void supportFormFactor_disabled() {
        assertTrue(DeviceFormFactor.isNonMultiDisplayContextOnTablet(mActivity));
        assertFalse(
                "e2e bottom chin should be disabled on tablet when feature is disabled",
                EdgeToEdgeUtils.isEdgeToEdgeBottomChinSupportedByDevice(mActivity));
    }

    @Test
    @Config(qualifiers = "sw600dp")
    @EnableFeatures(ChromeFeatureList.EDGE_TO_EDGE_TABLET + ":e2e_tablet_width_threshold/10000")
    public void supportFormFactor_minWidth() {
        assertTrue(DeviceFormFactor.isNonMultiDisplayContextOnTablet(mActivity));
        assertFalse(
                "e2e bottom chin should be disabled on tablet when width is less than min width",
                EdgeToEdgeUtils.isEdgeToEdgeBottomChinSupportedByDevice(mActivity));
    }

    @Test
    @Config(qualifiers = "sw600dp")
    public void testShouldShowBottomChinByDefaultOnTablet() {
        assertTrue(DeviceFormFactor.isNonMultiDisplayContextOnTablet(mActivity));

        DisplayUtil.setCurrentSmallestScreenWidthForTesting(600);
        assertTrue(EdgeToEdgeUtils.shouldShowBottomChinByDefaultOnTablet(mActivity));

        DisplayUtil.setCurrentSmallestScreenWidthForTesting(768);
        assertFalse(EdgeToEdgeUtils.shouldShowBottomChinByDefaultOnTablet(mActivity));

        DisplayUtil.setCurrentSmallestScreenWidthForTesting(800);
        assertFalse(EdgeToEdgeUtils.shouldShowBottomChinByDefaultOnTablet(mActivity));
    }

    @Test
    @Config(qualifiers = "sw600dp")
    @DisableFeatures(ChromeFeatureList.SHOW_BOTTOM_CHIN_ON_SMALL_TABLETS)
    public void testShouldShowBottomChinByDefaultOnTablet_featureDisabled() {
        assertTrue(DeviceFormFactor.isNonMultiDisplayContextOnTablet(mActivity));

        DisplayUtil.setCurrentSmallestScreenWidthForTesting(600);
        assertFalse(EdgeToEdgeUtils.shouldShowBottomChinByDefaultOnTablet(mActivity));
    }

    @Test
    public void supportConfigurationRecorded_unsupportToSupported() {
        // Simulate a 3-button navbar being added without activity recreation.
        EdgeToEdgeUtils.setHas3ButtonNavBarForTesting(true);
        assertFalse(EdgeToEdgeUtils.isEdgeToEdgeBottomChinSupportedByDevice(mActivity));
        mEdgeToEdgeControllerImpl.handleWindowInsets(mView, SYSTEM_BARS_WINDOW_INSETS);

        var watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Android.EdgeToEdge.SupportedConfigurationSwitch2",
                        SupportedConfigurationSwitch.FROM_UNSUPPORTED_TO_SUPPORTED);
        // Simulate a 3-button navbar being removed without activity recreation.
        EdgeToEdgeUtils.setHas3ButtonNavBarForTesting(false);
        mEdgeToEdgeControllerImpl.handleWindowInsets(mView, SYSTEM_BARS_WINDOW_INSETS);
        watcher.assertExpected();
    }

    @Test
    public void testViewportFitAfterListenerSet_ToNormal() {
        when(mTab.isNativePage()).thenReturn(false);
        when(mLayoutManager.getActiveLayoutType()).thenReturn(LayoutType.BROWSING);
        mTabProvider.set(mTab);
        verifyInteractions(mTab);
        assertFalse(
                "Shouldn't be opted into edge-to-edge.",
                mEdgeToEdgeControllerImpl.isPageOptedIntoEdgeToEdge());
        assertTrue(
                "Should be drawing edge-to-edge for the bottom chin.",
                mEdgeToEdgeControllerImpl.isDrawingToEdge());

        // Simulate a viewport fit change to kick off WindowInsetConsumer being hooked up.
        mEdgeToEdgeControllerImpl.getWebContentsObserver().viewportFitChanged(ViewportFit.COVER);

        Mockito.clearInvocations(mEdgeToEdgeManager);

        // Simulate another viewport fit change prior to #handleWindowInsets being called.
        mEdgeToEdgeControllerImpl.getWebContentsObserver().viewportFitChanged(ViewportFit.CONTAIN);

        // Simulate insets being available.
        assertNotNull(mWindowInsetsListenerCaptor.getValue());
        mWindowInsetsListenerCaptor
                .getValue()
                .onApplyWindowInsets(mView, SYSTEM_BARS_WINDOW_INSETS);
        assertFalse(
                "Shouldn't be opted into edge-to-edge after toggling viewport-fit.",
                mEdgeToEdgeControllerImpl.isPageOptedIntoEdgeToEdge());
        assertTrue(
                "Should still be drawing edge-to-edge after toggling viewport-fit to account for"
                        + " the bottom chin.",
                mEdgeToEdgeControllerImpl.isDrawingToEdge());
        assertEquals(
                Insets.of(0, TOP_INSET, 0, 0),
                mEdgeToEdgeControllerImpl.getAppliedContentViewPaddingForTesting());
    }

    @Test
    public void testViewportFitAfterListenerSet_ToEdge() {
        when(mLayoutManager.getActiveLayoutType()).thenReturn(LayoutType.BROWSING);
        when(mTab.isNativePage()).thenReturn(false);
        mTabProvider.set(mTab);
        verifyInteractions(mTab);
        assertFalse("Shouldn't be toEdge.", mEdgeToEdgeControllerImpl.isPageOptedIntoEdgeToEdge());
        verify(mChangeObserver, times(1))
                .onToEdgeChange(eq(BOTTOM_INSET), anyBoolean(), anyBoolean());

        // Simulate a viewport fit change to kick off WindowInsetConsumer being hooked up.
        mEdgeToEdgeControllerImpl.getWebContentsObserver().viewportFitChanged(ViewportFit.COVER);
        verify(mChangeObserver, times(2))
                .onToEdgeChange(eq(BOTTOM_INSET), anyBoolean(), anyBoolean());

        // Simulate another viewport fit change prior to #handleWindowInsets being called.
        mEdgeToEdgeControllerImpl.getWebContentsObserver().viewportFitChanged(ViewportFit.CONTAIN);
        verify(mChangeObserver, times(3))
                .onToEdgeChange(eq(BOTTOM_INSET), anyBoolean(), anyBoolean());

        Mockito.clearInvocations(mEdgeToEdgeManager);

        // Go back to edge.
        mEdgeToEdgeControllerImpl.getWebContentsObserver().viewportFitChanged(ViewportFit.COVER);
        verify(mChangeObserver, times(4))
                .onToEdgeChange(eq(BOTTOM_INSET), anyBoolean(), anyBoolean());

        // Simulate insets being available.
        assertNotNull(mWindowInsetsListenerCaptor.getValue());
        mWindowInsetsListenerCaptor
                .getValue()
                .onApplyWindowInsets(mView, SYSTEM_BARS_WINDOW_INSETS);
        assertTrue(
                "Should be opted into edge-to-edge after toggling viewport-fit.",
                mEdgeToEdgeControllerImpl.isPageOptedIntoEdgeToEdge());
        assertTrue(
                "Should be drawing toEdge after toggling viewport-fit.",
                mEdgeToEdgeControllerImpl.isDrawingToEdge());
        assertEquals(
                Insets.of(0, TOP_INSET, 0, 0),
                mEdgeToEdgeControllerImpl.getAppliedContentViewPaddingForTesting());
    }

    @Test
    public void safeAreaConstraint() {
        when(mLayoutManager.getActiveLayoutType()).thenReturn(LayoutType.BROWSING);
        when(mTab.isNativePage()).thenReturn(false);
        mTabProvider.set(mTab);
        verifyInteractions(mTab);
        assertFalse(
                "Safe area constraint should default to false.",
                mEdgeToEdgeControllerImpl.getHasSafeAreaConstraintForTesting());

        mEdgeToEdgeControllerImpl.getWebContentsObserver().safeAreaConstraintChanged(true);
        assertTrue(
                "Safe area constraint should be set by observer.",
                mEdgeToEdgeControllerImpl.getHasSafeAreaConstraintForTesting());
        verify(mChangeObserver).onSafeAreaConstraintChanged(true);

        mEdgeToEdgeControllerImpl.getWebContentsObserver().safeAreaConstraintChanged(false);
        assertFalse(
                "Safe area constraint should be removed by observer.",
                mEdgeToEdgeControllerImpl.getHasSafeAreaConstraintForTesting());
        verify(mChangeObserver).onSafeAreaConstraintChanged(false);
    }

    @Test
    public void noPadAdjustmentWhenNotDrawingToEdge() {
        mEdgeToEdgeControllerImpl.setIsOptedIntoBottomEdgeToEdgeForTesting(false);
        mEdgeToEdgeControllerImpl.setIsDrawingToBottomEdgeForTesting(false);
        mEdgeToEdgeControllerImpl.setSystemInsetsForTesting(SYSTEM_INSETS);
        mEdgeToEdgeControllerImpl.setKeyboardInsetsForTesting(null);

        MockPadAdjuster mockPadAdjuster = new MockPadAdjuster();
        mEdgeToEdgeControllerImpl.registerAdjuster(mockPadAdjuster);
        mockPadAdjuster.checkInsets(/* expectedTop= */ 0, /* expectedBottom= */ 0);
    }

    @Test
    public void toggleKeyboard_properlyPadAdjusters() {
        mEdgeToEdgeControllerImpl.setIsOptedIntoBottomEdgeToEdgeForTesting(true);
        mEdgeToEdgeControllerImpl.setIsDrawingToBottomEdgeForTesting(true);
        mEdgeToEdgeControllerImpl.setSystemInsetsForTesting(SYSTEM_INSETS);
        mEdgeToEdgeControllerImpl.setKeyboardInsetsForTesting(null);

        // Register a new pad adjuster. Without the keyboard or browser controls visible, the insets
        // should just match the system bottom inset.
        MockPadAdjuster mockPadAdjuster = new MockPadAdjuster();
        mEdgeToEdgeControllerImpl.registerAdjuster(mockPadAdjuster);
        mockPadAdjuster.checkInsets(/* expectedTop= */ 0, /* expectedBottom= */ BOTTOM_INSET);

        mEdgeToEdgeControllerImpl.handleWindowInsets(
                mView, SYSTEM_BARS_WINDOW_INSETS_WITH_KEYBOARD);
        mockPadAdjuster.checkInsets(/* expectedTop= */ 0, /* expectedBottom= */ 0);

        mEdgeToEdgeControllerImpl.handleWindowInsets(mView, SYSTEM_BARS_WINDOW_INSETS);
        mockPadAdjuster.checkInsets(/* expectedTop= */ 0, /* expectedBottom= */ BOTTOM_INSET);
    }

    @Test
    public void padAdjusters_keyboardInsetsEqualsNavHeight_adjustersPadded() {
        mEdgeToEdgeControllerImpl.setIsOptedIntoBottomEdgeToEdgeForTesting(true);
        mEdgeToEdgeControllerImpl.setIsDrawingToBottomEdgeForTesting(true);
        mEdgeToEdgeControllerImpl.setSystemInsetsForTesting(SYSTEM_INSETS);
        // IME bottom inset equals the navigation bar height (e.g. stylus handwriting with no soft
        // keyboard).
        mEdgeToEdgeControllerImpl.setKeyboardInsetsForTesting(NAVIGATION_BAR_INSETS);

        MockPadAdjuster mockPadAdjuster = new MockPadAdjuster();
        mEdgeToEdgeControllerImpl.registerAdjuster(mockPadAdjuster);
        mockPadAdjuster.checkInsets(/* expectedTop= */ 0, /* expectedBottom= */ BOTTOM_INSET);
    }

    @Test
    public void handleBrowserControls_properlyPadAdjusters() {
        int unused = -1;
        int browserControlsHeight = BOTTOM_INSET * 2;

        verify(mBrowserControlsStateProvider, atLeastOnce())
                .addObserver(eq(mEdgeToEdgeControllerImpl));

        mEdgeToEdgeControllerImpl.setIsOptedIntoBottomEdgeToEdgeForTesting(true);
        mEdgeToEdgeControllerImpl.setIsDrawingToBottomEdgeForTesting(true);
        mEdgeToEdgeControllerImpl.setSystemInsetsForTesting(SYSTEM_INSETS);
        mEdgeToEdgeControllerImpl.setKeyboardInsetsForTesting(null);

        // Register a new pad adjuster. Without the keyboard or browser controls visible, the insets
        // should just match the system bottom inset.
        MockPadAdjuster mockPadAdjuster = new MockPadAdjuster();
        mEdgeToEdgeControllerImpl.registerAdjuster(mockPadAdjuster);
        mockPadAdjuster.checkInsets(/* expectedTop= */ 0, /* expectedBottom= */ BOTTOM_INSET);

        // Sometimes, the controls offset can change even when browser controls aren't visible. This
        // should be a no-op.
        mEdgeToEdgeControllerImpl.onControlsOffsetChanged(
                unused,
                unused,
                /* topControlsMinHeightChanged= */ false,
                /* bottomOffset= */ browserControlsHeight,
                unused,
                /* bottomControlsMinHeightChanged= */ false,
                false,
                false);
        mockPadAdjuster.checkInsets(/* expectedTop= */ 0, /* expectedBottom= */ BOTTOM_INSET);

        // Show browser controls.
        mEdgeToEdgeControllerImpl.onBottomControlsHeightChanged(browserControlsHeight, unused);
        mockPadAdjuster.checkInsets(/* expectedTop= */ 0, /* expectedBottom= */ 0);

        // Scroll off browser controls gradually.
        mEdgeToEdgeControllerImpl.onControlsOffsetChanged(
                unused,
                unused,
                /* topControlsMinHeightChanged= */ false,
                /* bottomOffset= */ browserControlsHeight / 4,
                unused,
                /* bottomControlsMinHeightChanged= */ false,
                false,
                false);
        mockPadAdjuster.checkInsets(/* expectedTop= */ 0, /* expectedBottom= */ 0);
        mEdgeToEdgeControllerImpl.onControlsOffsetChanged(
                unused,
                unused,
                /* topControlsMinHeightChanged= */ false,
                /* bottomOffset= */ browserControlsHeight / 2,
                unused,
                /* bottomControlsMinHeightChanged= */ false,
                false,
                false);
        mockPadAdjuster.checkInsets(/* expectedTop= */ 0, /* expectedBottom= */ 0);
        mEdgeToEdgeControllerImpl.onControlsOffsetChanged(
                unused,
                unused,
                /* topControlsMinHeightChanged= */ false,
                /* bottomOffset= */ browserControlsHeight,
                unused,
                /* bottomControlsMinHeightChanged= */ false,
                false,
                false);
        mockPadAdjuster.checkInsets(/* expectedTop= */ 0, /* expectedBottom= */ BOTTOM_INSET);

        // Scroll the browser controls back up.
        mEdgeToEdgeControllerImpl.onControlsOffsetChanged(
                unused,
                unused,
                /* topControlsMinHeightChanged= */ false,
                /* bottomOffset= */ browserControlsHeight / 2,
                unused,
                /* bottomControlsMinHeightChanged= */ false,
                false,
                false);
        mockPadAdjuster.checkInsets(/* expectedTop= */ 0, /* expectedBottom= */ 0);
        mEdgeToEdgeControllerImpl.onControlsOffsetChanged(
                unused,
                unused,
                /* topControlsMinHeightChanged= */ false,
                /* bottomOffset= */ 0,
                unused,
                /* bottomControlsMinHeightChanged= */ false,
                false,
                false);
        mockPadAdjuster.checkInsets(/* expectedTop= */ 0, /* expectedBottom= */ 0);

        // Hide browser controls.
        mEdgeToEdgeControllerImpl.onBottomControlsHeightChanged(0, unused);
        mockPadAdjuster.checkInsets(/* expectedTop= */ 0, /* expectedBottom= */ BOTTOM_INSET);

        mEdgeToEdgeControllerImpl.unregisterAdjuster(mockPadAdjuster);
    }

    @Test
    public void handleBrowserControlsInTabSwitcher_properlyPadAdjusters() {
        int unused = -1;
        int browserControlsHeight = BOTTOM_INSET * 2;

        mEdgeToEdgeControllerImpl.setIsOptedIntoBottomEdgeToEdgeForTesting(true);
        mEdgeToEdgeControllerImpl.setIsDrawingToBottomEdgeForTesting(true);
        mEdgeToEdgeControllerImpl.setSystemInsetsForTesting(SYSTEM_INSETS);
        mEdgeToEdgeControllerImpl.setKeyboardInsetsForTesting(null);

        // Register a new pad adjuster. Without the keyboard or browser controls visible, the insets
        // should just match the system bottom inset.
        MockPadAdjuster mockPadAdjuster = new MockPadAdjuster();
        mEdgeToEdgeControllerImpl.registerAdjuster(mockPadAdjuster);
        mockPadAdjuster.checkInsets(/* expectedTop= */ 0, /* expectedBottom= */ BOTTOM_INSET);

        // Case 1: Tab Switcher active, Bottom Controls visible. Skip browser control check.
        when(mLayoutManager.getActiveLayoutType()).thenReturn(LayoutType.HUB);
        mEdgeToEdgeControllerImpl.onBottomControlsHeightChanged(browserControlsHeight, unused);
        mockPadAdjuster.checkInsets(/* expectedTop= */ 0, /* expectedBottom= */ BOTTOM_INSET);

        // Case 2: Browsing active, Bottom Controls visible. Should check browser control.
        when(mLayoutManager.getActiveLayoutType()).thenReturn(LayoutType.BROWSING);
        // Hide browser controls.
        mEdgeToEdgeControllerImpl.onBottomControlsHeightChanged(0, unused);
        mockPadAdjuster.checkInsets(/* expectedTop= */ 0, /* expectedBottom= */ BOTTOM_INSET);
        // Show browser controls.
        mEdgeToEdgeControllerImpl.onBottomControlsHeightChanged(browserControlsHeight, unused);
        mockPadAdjuster.checkInsets(/* expectedTop= */ 0, /* expectedBottom= */ 0);
    }

    @Test
    public void drawToBottomEdge_NoContentFitsWindowInsets() {
        Mockito.clearInvocations(mEdgeToEdgeManager);
        mEdgeToEdgeControllerImpl.drawToBottomEdge(
                /* pageOptedIntoBottomEdgeToEdge= */ false, /* changedWindowState= */ true);
        verify(mEdgeToEdgeManager, never()).setContentFitsWindowInsets(anyBoolean());
    }

    @Test
    public void drawToBottomEdge_EdgeToEdgeEverywhereDisabledForOem() {
        // Edge-to-edge everywhere is disabled for OEMs whose min version override is above the
        // running SDK (R).
        ShadowBuild.setManufacturer("fake_oem");
        EdgeToEdgeFieldTrialImpl.setEverywhereOverridesForTesting(
                "fake_oem", String.valueOf(VERSION_CODES.VANILLA_ICE_CREAM));
        assertFalse(EdgeToEdgeUtils.isEdgeToEdgeEverywhereEnabled());

        // Recreate the controller so it picks up the disabled state.
        mEdgeToEdgeControllerImpl.destroy();
        Mockito.clearInvocations(mOsWrapper, mEdgeToEdgeManager);
        mEdgeToEdgeControllerImpl =
                new EdgeToEdgeControllerImpl(
                        mActivity,
                        mWindowAndroid,
                        mTabProvider,
                        mOsWrapper,
                        mEdgeToEdgeManager,
                        mBrowserControlsStateProvider,
                        mLayoutManagerSupplier,
                        mFullscreenManager,
                        /* sideUiStateProviderSupplier= */ null);
        // The controller pads the root view itself when edge-to-edge everywhere is disabled.
        verify(mOsWrapper, times(1))
                .setPadding(
                        any(),
                        eq(0),
                        intThat(Matchers.greaterThan(0)),
                        eq(0),
                        intThat(Matchers.greaterThan(0)));

        Mockito.clearInvocations(mOsWrapper, mEdgeToEdgeManager);
        mEdgeToEdgeControllerImpl.setSystemInsetsForTesting(SYSTEM_INSETS);
        mEdgeToEdgeControllerImpl.drawToBottomEdge(
                /* pageOptedIntoBottomEdgeToEdge= */ true, /* changedWindowState= */ true);
        // #setContentFitsWindowInsets and mOsWrapper#setPadding should be called when E2E
        // everywhere is disabled.
        verify(mEdgeToEdgeManager, times(1)).setContentFitsWindowInsets(false);
        verify(mOsWrapper).setPadding(any(), eq(0), eq(TOP_INSET), eq(0), eq(0));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.EDGE_TO_EDGE_MONITOR_CONFIGURATIONS)
    public void drawToBottomEdge_configurationChanges_tappable() {
        EdgeToEdgeUtils.setHas3ButtonNavBarForTesting(null);

        assertTrue(EdgeToEdgeUtils.isEdgeToEdgeBottomChinSupportedByDevice(mActivity));
        when(mLayoutManager.getActiveLayoutType()).thenReturn(LayoutType.BROWSING);
        when(mTab.isNativePage()).thenReturn(false);
        mTabProvider.set(mTab);

        assertTrue(
                EdgeToEdgeControllerImpl.isBottomChinSupportedByConfiguration(
                        mActivity, mInsetObserver));
        mEdgeToEdgeControllerImpl.handleWindowInsets(mView, SYSTEM_BARS_WINDOW_INSETS);
        assertTrue(mEdgeToEdgeControllerImpl.isDrawingToEdge());

        // Simulate a tappable navigation bar.
        when(mInsetObserver.getLastRawWindowInsets()).thenReturn(SYSTEM_BARS_WITH_TAPPABLE_NAVBAR);

        assertFalse(
                EdgeToEdgeControllerImpl.isBottomChinSupportedByConfiguration(
                        mActivity, mInsetObserver));
        mEdgeToEdgeControllerImpl.handleWindowInsets(mView, SYSTEM_BARS_WITH_TAPPABLE_NAVBAR);
        assertFalse(
                "Drawing to edge should be false when the configuration is not supported.",
                mEdgeToEdgeControllerImpl.isDrawingToEdge());
        assertFalse(
                "Page opted into edge-to-edge should be false when the configuration is not"
                        + " supported.",
                mEdgeToEdgeControllerImpl.isPageOptedIntoEdgeToEdge());
        assertEquals(
                Insets.of(0, TOP_INSET, 0, BOTTOM_INSET),
                mEdgeToEdgeControllerImpl.getAppliedContentViewPaddingForTesting());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.EDGE_TO_EDGE_MONITOR_CONFIGURATIONS)
    public void drawToBottomEdge_configurationChanges_neitherTappableNorGesture() {
        EdgeToEdgeUtils.setHas3ButtonNavBarForTesting(null);

        assertTrue(EdgeToEdgeUtils.isEdgeToEdgeBottomChinSupportedByDevice(mActivity));
        when(mLayoutManager.getActiveLayoutType()).thenReturn(LayoutType.BROWSING);
        when(mTab.isNativePage()).thenReturn(false);
        mTabProvider.set(mTab);

        assertTrue(
                EdgeToEdgeControllerImpl.isBottomChinSupportedByConfiguration(
                        mActivity, mInsetObserver));
        mEdgeToEdgeControllerImpl.handleWindowInsets(mView, SYSTEM_BARS_WINDOW_INSETS);
        assertTrue(mEdgeToEdgeControllerImpl.isDrawingToEdge());

        // Simulate a tappable navigation bar.
        when(mInsetObserver.getLastRawWindowInsets())
                .thenReturn(SYSTEM_BARS_NEITHER_TAPPABLE_NOR_GESTURE_NAV);

        assertFalse(
                EdgeToEdgeControllerImpl.isBottomChinSupportedByConfiguration(
                        mActivity, mInsetObserver));
        mEdgeToEdgeControllerImpl.handleWindowInsets(
                mView, SYSTEM_BARS_NEITHER_TAPPABLE_NOR_GESTURE_NAV);
        assertFalse(
                "Drawing to edge should be false when the configuration is not supported.",
                mEdgeToEdgeControllerImpl.isDrawingToEdge());
        assertFalse(
                "Page opted into edge-to-edge should be false when the configuration is not"
                        + " supported.",
                mEdgeToEdgeControllerImpl.isPageOptedIntoEdgeToEdge());
        assertEquals(
                Insets.of(0, TOP_INSET, 0, BOTTOM_INSET),
                mEdgeToEdgeControllerImpl.getAppliedContentViewPaddingForTesting());
    }

    @Test
    @DisableFeatures(ChromeFeatureList.EDGE_TO_EDGE_USE_BACKUP_NAVBAR_INSETS)
    @EnableFeatures(ChromeFeatureList.EDGE_TO_EDGE_MONITOR_CONFIGURATIONS)
    public void handleWindowInsets_backupInsetsDisabled() {
        TestChangeObserver changeObserver = new TestChangeObserver();
        mEdgeToEdgeControllerImpl.registerObserver(changeObserver);

        when(mLayoutManager.getActiveLayoutType()).thenReturn(LayoutType.BROWSING);
        when(mTab.isNativePage()).thenReturn(false);
        mTabProvider.set(mTab);

        try (var watcher =
                HistogramWatcher.newBuilder()
                        .expectNoRecords(
                                "Android.EdgeToEdge.BackupNavbarInsets.EdgeToEdgeController")
                        .build()) {
            when(mInsetObserver.getLastRawWindowInsets()).thenReturn(SYSTEM_BARS_WINDOW_INSETS);
            mEdgeToEdgeControllerImpl.handleWindowInsets(mView, SYSTEM_BARS_WINDOW_INSETS);
        }
        assertTrue(mEdgeToEdgeControllerImpl.isDrawingToEdge());
        assertEquals(
                "The controller should be using the system bar insets.",
                Insets.of(0, TOP_INSET, 0, 0),
                mEdgeToEdgeControllerImpl.getAppliedContentViewPaddingForTesting());
        changeObserver.verify(
                "The system bars are providing a bottom inset and the controller should be"
                        + " drawing toEdge.",
                BOTTOM_INSET,
                /* isDrawingToEdge= */ true,
                /* isPageOptInToEdge= */ false);

        try (var watcher =
                HistogramWatcher.newBuilder()
                        .expectNoRecords(
                                "Android.EdgeToEdge.BackupNavbarInsets.EdgeToEdgeController")
                        .build()) {
            when(mInsetObserver.getLastRawWindowInsets())
                    .thenReturn(GESTURE_NAV_INSETS_MISSING_NAVBAR);
            mEdgeToEdgeControllerImpl.handleWindowInsets(mView, GESTURE_NAV_INSETS_MISSING_NAVBAR);
        }
        assertFalse(mEdgeToEdgeControllerImpl.isDrawingToEdge());
        assertEquals(
                "The controller should be using the system bar insets, even though the navbar"
                        + " insets are zero.",
                Insets.of(0, TOP_INSET, 0, 0),
                mEdgeToEdgeControllerImpl.getAppliedContentViewPaddingForTesting());
        changeObserver.verify(
                "The system bars have no bottom inset, and backup insets are disabled, so the"
                        + " controller should not be drawing toEdge.",
                0,
                /* isDrawingToEdge= */ false,
                /* isPageOptInToEdge= */ false);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.EDGE_TO_EDGE_MONITOR_CONFIGURATIONS)
    public void handleWindowInsets_useTappableElementForBackupInsets() {
        EdgeToEdgeUtils.setHas3ButtonNavBarForTesting(null);
        TestChangeObserver changeObserver = new TestChangeObserver();
        mEdgeToEdgeControllerImpl.registerObserver(changeObserver);

        when(mLayoutManager.getActiveLayoutType()).thenReturn(LayoutType.BROWSING);
        when(mTab.isNativePage()).thenReturn(false);
        mTabProvider.set(mTab);

        try (var watcher =
                HistogramWatcher.newBuilder()
                        .expectNoRecords(
                                "Android.EdgeToEdge.BackupNavbarInsets.EdgeToEdgeController")
                        .build()) {
            when(mInsetObserver.getLastRawWindowInsets())
                    .thenReturn(SYSTEM_BARS_WITH_TAPPABLE_NAVBAR);
            mEdgeToEdgeControllerImpl.handleWindowInsets(mView, SYSTEM_BARS_WITH_TAPPABLE_NAVBAR);
        }
        assertFalse(mEdgeToEdgeControllerImpl.isDrawingToEdge());
        assertEquals(
                "The controller should be using the system bar insets.",
                Insets.of(0, TOP_INSET, 0, BOTTOM_INSET),
                mEdgeToEdgeControllerImpl.getAppliedContentViewPaddingForTesting());
        changeObserver.verify(
                "The system bars are providing a bottom inset.",
                BOTTOM_INSET,
                /* isDrawingToEdge= */ false,
                /* isPageOptInToEdge= */ false);

        try (var watcher =
                HistogramWatcher.newBuilder()
                        .expectNoRecords(
                                "Android.EdgeToEdge.BackupNavbarInsets.EdgeToEdgeController")
                        .build()) {
            when(mInsetObserver.getLastRawWindowInsets())
                    .thenReturn(SYSTEM_BARS_WITH_TAPPABLE_MISSING_NAVBAR);
            mEdgeToEdgeControllerImpl.handleWindowInsets(
                    mView, SYSTEM_BARS_WITH_TAPPABLE_MISSING_NAVBAR);
        }
        assertFalse(mEdgeToEdgeControllerImpl.isDrawingToEdge());
        assertEquals(
                "The controller should receive backup navbar insets sourced from the mandatory"
                        + " system gesture insets.",
                Insets.of(0, TOP_INSET, 0, BOTTOM_INSET),
                mEdgeToEdgeControllerImpl.getAppliedContentViewPaddingForTesting());
        changeObserver.verify(
                "The tappable element should be used as a backup for the bottom inset, and the"
                        + " controller should not be drawing toEdge.",
                BOTTOM_INSET,
                /* isDrawingToEdge= */ false,
                /* isPageOptInToEdge= */ false);
    }

    @Test
    @EnableFeatures({
        ChromeFeatureList.EDGE_TO_EDGE_USE_BACKUP_NAVBAR_INSETS,
        ChromeFeatureList.EDGE_TO_EDGE_MONITOR_CONFIGURATIONS
    })
    public void handleWindowInsets_hasSeenNonZeroNavBar_doNotUseBackupInsets() {
        TestChangeObserver changeObserver = new TestChangeObserver();
        mEdgeToEdgeControllerImpl.registerObserver(changeObserver);

        when(mLayoutManager.getActiveLayoutType()).thenReturn(LayoutType.BROWSING);
        when(mTab.isNativePage()).thenReturn(false);
        mTabProvider.set(mTab);
        when(mInsetObserver.hasSeenNonZeroNavigationBarInsets()).thenReturn(true);

        try (var watcher =
                HistogramWatcher.newBuilder()
                        .expectNoRecords(
                                "Android.EdgeToEdge.BackupNavbarInsets.EdgeToEdgeController")
                        .build()) {
            when(mInsetObserver.getLastRawWindowInsets()).thenReturn(SYSTEM_BARS_WINDOW_INSETS);
            mEdgeToEdgeControllerImpl.handleWindowInsets(mView, SYSTEM_BARS_WINDOW_INSETS);
        }
        assertTrue(mEdgeToEdgeControllerImpl.isDrawingToEdge());
        assertEquals(
                "The controller should be using the system bar insets.",
                Insets.of(0, TOP_INSET, 0, 0),
                mEdgeToEdgeControllerImpl.getAppliedContentViewPaddingForTesting());
        changeObserver.verify(
                "The system bars are providing a bottom inset, and the controller should be drawing"
                        + " toEdge.",
                BOTTOM_INSET,
                /* isDrawingToEdge= */ true,
                /* isPageOptInToEdge= */ false);

        try (var watcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                "Android.EdgeToEdge.BackupNavbarInsets.EdgeToEdgeController",
                                EdgeToEdgeManager.BackupNavbarInsetsSource.FILTERED_WEAKER_SIGNALS)
                        .build()) {
            when(mInsetObserver.getLastRawWindowInsets())
                    .thenReturn(GESTURE_NAV_INSETS_MISSING_NAVBAR);
            mEdgeToEdgeControllerImpl.handleWindowInsets(mView, GESTURE_NAV_INSETS_MISSING_NAVBAR);
        }
        assertFalse(mEdgeToEdgeControllerImpl.isDrawingToEdge());
        assertEquals(
                "The controller should receive backup navbar insets sourced from the mandatory"
                        + " system gesture insets.",
                Insets.of(0, TOP_INSET, 0, 0),
                mEdgeToEdgeControllerImpl.getAppliedContentViewPaddingForTesting());
        changeObserver.verify(
                "The mandatory system gestures should not be used as a backup after a non-zero"
                        + " navigation bar inset has been seen, and the controller should not be"
                        + " drawing toEdge.",
                0,
                /* isDrawingToEdge= */ false,
                /* isPageOptInToEdge= */ false);
    }

    @Test
    @EnableFeatures({
        ChromeFeatureList.EDGE_TO_EDGE_USE_BACKUP_NAVBAR_INSETS + ":use_gesture_insets/true",
        ChromeFeatureList.EDGE_TO_EDGE_MONITOR_CONFIGURATIONS
    })
    public void handleWindowInsets_useMandatoryGesturesForBackupInsets() {
        TestChangeObserver changeObserver = new TestChangeObserver();
        mEdgeToEdgeControllerImpl.registerObserver(changeObserver);

        when(mLayoutManager.getActiveLayoutType()).thenReturn(LayoutType.BROWSING);
        when(mTab.isNativePage()).thenReturn(false);
        mTabProvider.set(mTab);
        when(mInsetObserver.hasSeenNonZeroNavigationBarInsets()).thenReturn(false);

        try (var watcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                "Android.EdgeToEdge.BackupNavbarInsets.EdgeToEdgeController",
                                EdgeToEdgeManager.BackupNavbarInsetsSource
                                        .MANDATORY_SYSTEM_GESTURES)
                        .build()) {
            when(mInsetObserver.getLastRawWindowInsets())
                    .thenReturn(GESTURE_NAV_INSETS_MISSING_NAVBAR);
            mEdgeToEdgeControllerImpl.handleWindowInsets(mView, GESTURE_NAV_INSETS_MISSING_NAVBAR);
        }
        assertTrue(mEdgeToEdgeControllerImpl.isDrawingToEdge());
        assertEquals(
                "The controller should receive backup navbar insets sourced from the mandatory"
                        + " system gesture insets.",
                Insets.of(0, TOP_INSET, 0, 0),
                mEdgeToEdgeControllerImpl.getAppliedContentViewPaddingForTesting());
        changeObserver.verify(
                "The mandatory system gestures should be used as a backup for the bottom inset, and"
                        + " the controller should be drawing toEdge.",
                BOTTOM_INSET,
                /* isDrawingToEdge= */ true,
                /* isPageOptInToEdge= */ false);
    }

    @Test
    @EnableFeatures({
        ChromeFeatureList.EDGE_TO_EDGE_USE_BACKUP_NAVBAR_INSETS,
        ChromeFeatureList.EDGE_TO_EDGE_MONITOR_CONFIGURATIONS
    })
    public void handleWindowInsets_noOptionsForBackupInsets() {
        TestChangeObserver changeObserver = new TestChangeObserver();
        mEdgeToEdgeControllerImpl.registerObserver(changeObserver);

        when(mLayoutManager.getActiveLayoutType()).thenReturn(LayoutType.BROWSING);
        when(mTab.isNativePage()).thenReturn(false);
        mTabProvider.set(mTab);
        when(mInsetObserver.hasSeenNonZeroNavigationBarInsets()).thenReturn(false);

        try (var watcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                "Android.EdgeToEdge.BackupNavbarInsets.EdgeToEdgeController",
                                EdgeToEdgeManager.BackupNavbarInsetsSource.NO_APPLICABLE_BACKUP)
                        .build()) {
            when(mInsetObserver.getLastRawWindowInsets())
                    .thenReturn(GESTURE_NAV_INSETS_MISSING_ALL_BOTTOM_INSETS);
            mEdgeToEdgeControllerImpl.handleWindowInsets(
                    mView, GESTURE_NAV_INSETS_MISSING_ALL_BOTTOM_INSETS);
        }
        // In practice, it doesn't matter if the controller is drawing toEdge or not, as any applied
        // padding will be zero anyways.
        assertFalse(mEdgeToEdgeControllerImpl.isDrawingToEdge());
        assertEquals(
                "The controller should receive backup navbar insets sourced from the mandatory"
                        + " system gesture insets.",
                Insets.of(0, TOP_INSET, 0, 0),
                mEdgeToEdgeControllerImpl.getAppliedContentViewPaddingForTesting());
        changeObserver.verify(
                "No options have possible backup insets.",
                0,
                /* isDrawingToEdge= */ false,
                /* isPageOptInToEdge= */ false);
    }

    @Test
    public void hasSeenTappableNavigationBarInsets() {
        EdgeToEdgeUtils.setHas3ButtonNavBarForTesting(null);
        Window window = mockWindowWithRootInsets(SYSTEM_BARS_WITH_TAPPABLE_NAVBAR);
        assertTrue(
                "Insets should be considered has tappable nav bar.",
                EdgeToEdgeUtils.hasTappableNavigationBar(window));

        window = mockWindowWithRootInsets(SYSTEM_BARS_WINDOW_INSETS);
        assertFalse(
                "Insets should be considered not has tappable nav bar.",
                EdgeToEdgeUtils.hasTappableNavigationBar(window));
    }

    @Test
    public void pushSafeAreaInsetUpdate_notDrawingToBottomEdge() {
        mEdgeToEdgeControllerImpl.setIsDrawingToBottomEdgeForTesting(false);
        doReturn(false).when(mFullscreenManager).getPersistentFullscreenMode();
        mEdgeToEdgeControllerImpl.onBottomControlsHeightChanged(0, 0);
        assertBottomInsetForSafeArea(0);
    }

    @Test
    public void pushSafeAreaInsetUpdate_drawingToBottomEdgeInFullscreen() {
        mEdgeToEdgeControllerImpl.setIsDrawingToBottomEdgeForTesting(true);
        doReturn(true).when(mFullscreenManager).getPersistentFullscreenMode();
        mEdgeToEdgeControllerImpl.setSystemInsetsForTesting(SYSTEM_INSETS);
        mEdgeToEdgeControllerImpl.onBottomControlsHeightChanged(0, 0);
        assertBottomInsetForSafeArea(0);
    }

    @Test
    public void pushSafeAreaInsetUpdate_drawingToBottomEdgeNoPadding() {
        mEdgeToEdgeControllerImpl.setIsDrawingToBottomEdgeForTesting(true);
        doReturn(false).when(mFullscreenManager).getPersistentFullscreenMode();
        mEdgeToEdgeControllerImpl.setSystemInsetsForTesting(SYSTEM_INSETS);
        mEdgeToEdgeControllerImpl.onBottomControlsHeightChanged(0, 0);
        assertBottomInsetForSafeArea(BOTTOM_INSET);
    }

    @Test
    public void pushSafeAreaInsetUpdate_drawingToBottomEdgeWithKeyboardPadding() {
        mEdgeToEdgeControllerImpl.setIsDrawingToBottomEdgeForTesting(true);
        doReturn(false).when(mFullscreenManager).getPersistentFullscreenMode();
        mEdgeToEdgeControllerImpl.setSystemInsetsForTesting(SYSTEM_INSETS);
        mEdgeToEdgeControllerImpl.setKeyboardInsetsForTesting(IME_INSETS_KEYBOARD);

        mEdgeToEdgeControllerImpl.onBottomControlsHeightChanged(0, 0);

        assertBottomInsetForSafeArea(0);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.EDGE_TO_EDGE_TOP_INSET)
    public void pushSafeAreaInsetUpdate_notDrawingToTopEdge() {
        mEdgeToEdgeControllerImpl.setConsumeTopInsetForTesting(false);
        doReturn(false).when(mFullscreenManager).getPersistentFullscreenMode();
        mEdgeToEdgeControllerImpl.setSystemInsetsForTesting(SYSTEM_INSETS);
        mEdgeToEdgeControllerImpl.onBottomControlsHeightChanged(0, 0);
        assertTopInsetForSafeArea(0);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.EDGE_TO_EDGE_TOP_INSET)
    public void pushSafeAreaInsetUpdate_drawingToTopEdgeNoPadding() {
        mEdgeToEdgeControllerImpl.setConsumeTopInsetForTesting(true);
        doReturn(false).when(mFullscreenManager).getPersistentFullscreenMode();
        mEdgeToEdgeControllerImpl.setSystemInsetsForTesting(SYSTEM_INSETS);
        mEdgeToEdgeControllerImpl.onBottomControlsHeightChanged(0, 0);
        assertTopInsetForSafeArea(TOP_INSET);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.EDGE_TO_EDGE_TOP_INSET)
    public void pushSafeAreaInsetUpdate_drawingToTopEdgeInFullscreen() {
        mEdgeToEdgeControllerImpl.setConsumeTopInsetForTesting(true);
        doReturn(true).when(mFullscreenManager).getPersistentFullscreenMode();
        mEdgeToEdgeControllerImpl.setSystemInsetsForTesting(SYSTEM_INSETS);
        mEdgeToEdgeControllerImpl.onBottomControlsHeightChanged(0, 0);
        assertTopInsetForSafeArea(0);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.EDGE_TO_EDGE_TOP_INSET)
    public void pushSafeAreaInsetUpdate_topEdgeViewportFitChangedAndStatusIndicator() {
        ChromeFeatureList.sEdgeToEdgeTopInsetEnableTopEdgeToEdge.setForTesting(true);
        doReturn(false).when(mFullscreenManager).getPersistentFullscreenMode();
        when(mTab.isNativePage()).thenReturn(false);
        when(mTab.getWebContents()).thenReturn(mWebContents);
        mEdgeToEdgeControllerImpl.onTabSwitched(mTab);
        mEdgeToEdgeControllerImpl.handleWindowInsets(mView, SYSTEM_BARS_WINDOW_INSETS);
        assertTopInsetForSafeArea(0);

        clearInvocations(mInsetObserver);
        mEdgeToEdgeControllerImpl.getWebContentsObserver().viewportFitChanged(ViewportFit.COVER);
        assertTopInsetForSafeArea(TOP_INSET);

        clearInvocations(mInsetObserver);
        mEdgeToEdgeControllerImpl.setStatusIndicatorVisible(true);
        assertTopInsetForSafeArea(0);

        clearInvocations(mInsetObserver);
        mEdgeToEdgeControllerImpl.setStatusIndicatorVisible(false);
        assertTopInsetForSafeArea(TOP_INSET);
    }

    @Test
    @EnableFeatures(EDGE_TO_EDGE_TOP_INSET_WITH_TOP_E2E)
    public void pushSafeAreaInsetUpdate_notDrawingToSideEdge() {
        when(mLayoutManager.getActiveLayoutType()).thenReturn(LayoutType.BROWSING);
        when(mTab.isNativePage()).thenReturn(false);
        mTabProvider.set(mTab);
        mEdgeToEdgeControllerImpl.getWebContentsObserver().viewportFitChanged(ViewportFit.AUTO);
        doReturn(false).when(mFullscreenManager).getPersistentFullscreenMode();
        mEdgeToEdgeControllerImpl.setDisplayCutoutInsetsForTesting(Insets.of(40, 0, 50, 0));
        clearInvocations(mInsetObserver);
        mEdgeToEdgeControllerImpl.onBottomControlsHeightChanged(0, 0);
        assertLeftInsetForSafeArea(0);
        assertRightInsetForSafeArea(0);
    }

    @Test
    @EnableFeatures(EDGE_TO_EDGE_TOP_INSET_WITH_TOP_E2E)
    public void pushSafeAreaInsetUpdate_drawingToSideEdgeNoPadding() {
        when(mLayoutManager.getActiveLayoutType()).thenReturn(LayoutType.BROWSING);
        when(mTab.isNativePage()).thenReturn(false);
        mTabProvider.set(mTab);
        mEdgeToEdgeControllerImpl.getWebContentsObserver().viewportFitChanged(ViewportFit.COVER);
        doReturn(false).when(mFullscreenManager).getPersistentFullscreenMode();
        mEdgeToEdgeControllerImpl.setDisplayCutoutInsetsForTesting(Insets.of(40, 0, 50, 0));
        clearInvocations(mInsetObserver);
        mEdgeToEdgeControllerImpl.onBottomControlsHeightChanged(0, 0);
        assertLeftInsetForSafeArea(40);
        assertRightInsetForSafeArea(50);
    }

    @Test
    @EnableFeatures(EDGE_TO_EDGE_TOP_INSET_WITH_TOP_E2E)
    public void pushSafeAreaInsetUpdate_drawingToSideEdgeInFullscreen() {
        when(mLayoutManager.getActiveLayoutType()).thenReturn(LayoutType.BROWSING);
        when(mTab.isNativePage()).thenReturn(false);
        mTabProvider.set(mTab);
        mEdgeToEdgeControllerImpl.getWebContentsObserver().viewportFitChanged(ViewportFit.COVER);
        doReturn(true).when(mFullscreenManager).getPersistentFullscreenMode();
        mEdgeToEdgeControllerImpl.setDisplayCutoutInsetsForTesting(Insets.of(40, 0, 50, 0));
        clearInvocations(mInsetObserver);
        mEdgeToEdgeControllerImpl.onBottomControlsHeightChanged(0, 0);
        assertLeftInsetForSafeArea(0);
        assertRightInsetForSafeArea(0);
    }

    void assertToEdgeExpectations() {
        // Pad the top only, bottom is ToEdge.
        Insets appliedPadding = mEdgeToEdgeControllerImpl.getAppliedContentViewPaddingForTesting();
        assertEquals(0, appliedPadding.left);
        assertTrue(appliedPadding.top > 0);
        assertEquals(0, appliedPadding.right);
        assertEquals(0, appliedPadding.bottom);
    }

    void assertToNormalExpectations() {
        // Pad the top and the bottom to keep it all normal.
        Insets appliedPadding = mEdgeToEdgeControllerImpl.getAppliedContentViewPaddingForTesting();
        assertEquals(0, appliedPadding.left);
        assertTrue(appliedPadding.top > 0);
        assertEquals(0, appliedPadding.right);
        assertTrue(appliedPadding.bottom > 0);
    }

    void assertNoChangeExpectations(Insets previousPadding) {
        assertEquals(
                previousPadding,
                mEdgeToEdgeControllerImpl.getAppliedContentViewPaddingForTesting());
    }

    void verifyInteractions(Tab tab) {
        verify(tab, atLeastOnce()).addObserver(any());
        verify(tab, atLeastOnce()).getWebContents();
    }

    void assertBottomInsetForSafeArea(int bottomInset) {
        ArgumentCaptor<Insets> captor = ArgumentCaptor.forClass(Insets.class);
        verify(mInsetObserver, atLeastOnce()).updateSafeAreaInsetsForEdgeToEdge(captor.capture());
        assertEquals(
                "Bottom insets for safe area does not match.",
                bottomInset,
                captor.getValue().bottom);
    }

    void assertTopInsetForSafeArea(int topInset) {
        ArgumentCaptor<Insets> captor = ArgumentCaptor.forClass(Insets.class);
        verify(mInsetObserver, atLeastOnce()).updateSafeAreaInsetsForEdgeToEdge(captor.capture());
        assertEquals("Top insets for safe area does not match.", topInset, captor.getValue().top);
    }

    void assertLeftInsetForSafeArea(int leftInset) {
        ArgumentCaptor<Insets> captor = ArgumentCaptor.forClass(Insets.class);
        verify(mInsetObserver, atLeastOnce()).updateSafeAreaInsetsForEdgeToEdge(captor.capture());
        assertEquals(
                "Left insets for safe area does not match.", leftInset, captor.getValue().left);
    }

    void assertRightInsetForSafeArea(int rightInset) {
        ArgumentCaptor<Insets> captor = ArgumentCaptor.forClass(Insets.class);
        verify(mInsetObserver, atLeastOnce()).updateSafeAreaInsetsForEdgeToEdge(captor.capture());
        assertEquals(
                "Right insets for safe area does not match.", rightInset, captor.getValue().right);
    }

    // --- Top Edge-to-Edge Migrated Tests (from TopInsetCoordinatorUnitTest) ---

    @Test
    @EnableFeatures(ChromeFeatureList.EDGE_TO_EDGE_TOP_INSET)
    public void testOnApplyWindowInsets_Top_ConsumeTopInset() {
        when(mTab.isNativePage()).thenReturn(true);
        when(mTab.getUrl()).thenReturn(JUnitTestGURLs.NTP_URL);
        when(mTab.getNativePage()).thenReturn(mKeyNativePage);
        when(mKeyNativePage.supportsEdgeToEdgeOnTop()).thenReturn(true);
        mEdgeToEdgeControllerImpl.onTabSwitched(mTab);

        WindowInsetsCompat result =
                mEdgeToEdgeControllerImpl.handleWindowInsets(mView, SYSTEM_BARS_WINDOW_INSETS);

        assertTrue(mEdgeToEdgeControllerImpl.isDrawingToTopEdge());
        assertEquals(Insets.NONE, result.getInsets(WindowInsetsCompat.Type.statusBars()));
    }

    @Test
    @DisableFeatures(ChromeFeatureList.EDGE_TO_EDGE_TOP_INSET)
    public void testOnApplyWindowInsets_Top_DisabledFlag_DoNotConsumeTopInset() {
        when(mTab.isNativePage()).thenReturn(true);
        when(mTab.getUrl()).thenReturn(JUnitTestGURLs.NTP_URL);
        when(mTab.getNativePage()).thenReturn(mKeyNativePage);
        when(mKeyNativePage.supportsEdgeToEdgeOnTop()).thenReturn(true);
        mEdgeToEdgeControllerImpl.onTabSwitched(mTab);

        WindowInsetsCompat result =
                mEdgeToEdgeControllerImpl.handleWindowInsets(mView, SYSTEM_BARS_WINDOW_INSETS);

        // Consumption should be done through the TopInsetCoordinator instead of from the
        // EdgeToEdgeController.
        assertFalse(mEdgeToEdgeControllerImpl.isDrawingToTopEdge());
        assertNotEquals(Insets.NONE, result.getInsets(WindowInsetsCompat.Type.statusBars()));
    }

    @Test
    @Config(sdk = VERSION_CODES.Q)
    @EnableFeatures(ChromeFeatureList.EDGE_TO_EDGE_TOP_INSET)
    public void testOnApplyWindowInsets_Top_BelowAndroidR_DoNotConsumeTopInset() {
        assertFalse(EdgeToEdgeUtils.isEdgeToEdgeRefactorEnabled());
        when(mTab.isNativePage()).thenReturn(true);
        when(mTab.getUrl()).thenReturn(JUnitTestGURLs.NTP_URL);
        when(mTab.getNativePage()).thenReturn(mKeyNativePage);
        when(mKeyNativePage.supportsEdgeToEdgeOnTop()).thenReturn(true);
        mEdgeToEdgeControllerImpl.onTabSwitched(mTab);

        WindowInsetsCompat result =
                mEdgeToEdgeControllerImpl.handleWindowInsets(mView, SYSTEM_BARS_WINDOW_INSETS);

        assertFalse(mEdgeToEdgeControllerImpl.isDrawingToTopEdge());
        assertNotEquals(Insets.NONE, result.getInsets(WindowInsetsCompat.Type.statusBars()));
    }

    @Test
    @DisableFeatures(ChromeFeatureList.EDGE_TO_EDGE_TOP_INSET)
    public void testIsTopEdgeToEdgeEnabled_Disabled() {
        assertFalse(EdgeToEdgeUtils.isEdgeToEdgeRefactorEnabled());
        assertFalse(EdgeToEdgeUtils.isTopEdgeToEdgeEnabled());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.EDGE_TO_EDGE_TOP_INSET)
    public void testIsTopEdgeToEdgeEnabled_Default() {
        assertTrue(EdgeToEdgeUtils.isEdgeToEdgeRefactorEnabled());
        assertFalse(EdgeToEdgeUtils.isTopEdgeToEdgeEnabled());
    }

    @Test
    @EnableFeatures({EDGE_TO_EDGE_TOP_INSET_REFACTOR_ONLY})
    public void testIsTopEdgeToEdgeEnabled_RefactorOnly() {
        assertTrue(EdgeToEdgeUtils.isEdgeToEdgeRefactorEnabled());
        assertFalse(EdgeToEdgeUtils.isTopEdgeToEdgeEnabled());
    }

    @Test
    @EnableFeatures({EDGE_TO_EDGE_TOP_INSET_WITH_TOP_E2E})
    public void testIsTopEdgeToEdgeEnabled_RefactorAndTopEdgeToEdge() {
        assertTrue(EdgeToEdgeUtils.isEdgeToEdgeRefactorEnabled());
        assertTrue(EdgeToEdgeUtils.isTopEdgeToEdgeEnabled());
    }

    @Test
    @Config(sdk = VERSION_CODES.Q)
    @EnableFeatures({EDGE_TO_EDGE_TOP_INSET_WITH_TOP_E2E})
    public void testIsTopEdgeToEdgeEnabled_BelowAndroidR() {
        assertFalse(EdgeToEdgeUtils.isEdgeToEdgeRefactorEnabled());
        assertFalse(EdgeToEdgeUtils.isTopEdgeToEdgeEnabled());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.EDGE_TO_EDGE_TOP_INSET)
    public void testOnApplyWindowInsets_Top_DoNotConsumeTopInset() {
        when(mTab.isNativePage()).thenReturn(false);
        mEdgeToEdgeControllerImpl.onTabSwitched(mTab);

        mEdgeToEdgeControllerImpl.handleWindowInsets(mView, SYSTEM_BARS_WINDOW_INSETS);

        assertFalse(mEdgeToEdgeControllerImpl.isDrawingToTopEdge());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.EDGE_TO_EDGE_TOP_INSET)
    public void testOnApplyWindowInsets_Top_ToolbarSwipe() {
        clearInvocations(mTopInsetObserver);

        when(mLayoutManager.getActiveLayoutType()).thenReturn(LayoutType.TOOLBAR_SWIPE);
        mEdgeToEdgeControllerImpl.onTabSwitched(null);

        mEdgeToEdgeControllerImpl.handleWindowInsets(mView, SYSTEM_BARS_WINDOW_INSETS);

        assertFalse(mEdgeToEdgeControllerImpl.isDrawingToTopEdge());
        // Verify that notifyObservers() is called because it's a toolbar swipe.
        verify(mTopInsetObserver)
                .onToEdgeChange(eq(TOP_INSET), eq(false), eq(LayoutType.TOOLBAR_SWIPE));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.EDGE_TO_EDGE_TOP_INSET)
    public void testOnApplyWindowInsets_Top_TabSwitcher_NotifiesObservers() {
        clearInvocations(mTopInsetObserver);

        when(mLayoutManager.getActiveLayoutType()).thenReturn(LayoutType.HUB);
        mEdgeToEdgeControllerImpl.onTabSwitched(null);

        mEdgeToEdgeControllerImpl.handleWindowInsets(mView, SYSTEM_BARS_WINDOW_INSETS);

        assertFalse(mEdgeToEdgeControllerImpl.isDrawingToTopEdge());
        // Verify that notifyTopInsetObservers() notifies observers in the Hub even with a null tab
        // so the toolbar can clear stale NTP top padding when entering the Hub.
        verify(mTopInsetObserver).onToEdgeChange(eq(TOP_INSET), eq(false), eq(LayoutType.HUB));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.EDGE_TO_EDGE_TOP_INSET)
    public void testOnTabSwitched_Top_RetriggerOnApplyWindowInsets() {
        // 1. Verifies that retriggerOnApplyWindowInsets() is called when switching to an NTP tab.
        clearInvocations(mInsetObserver);
        when(mTab.isNativePage()).thenReturn(true);
        when(mTab.getUrl()).thenReturn(JUnitTestGURLs.NTP_URL);
        when(mTab.getNativePage()).thenReturn(mKeyNativePage);
        when(mKeyNativePage.supportsEdgeToEdgeOnTop()).thenReturn(true);
        mEdgeToEdgeControllerImpl.onTabSwitched(mTab);
        verify(mInsetObserver).retriggerOnApplyWindowInsets();

        // 2. Verifies that retriggerOnApplyWindowInsets() is called when switching from NTP to a
        // regular tab.
        clearInvocations(mInsetObserver);
        Tab regularTab1 = Mockito.mock(Tab.class);
        when(regularTab1.getUrl()).thenReturn(JUnitTestGURLs.URL_1);
        when(regularTab1.isNativePage()).thenReturn(false);
        when(regularTab1.getUserDataHost()).thenReturn(new org.chromium.base.UserDataHost());
        mEdgeToEdgeControllerImpl.onTabSwitched(regularTab1);
        verify(mInsetObserver).retriggerOnApplyWindowInsets();

        // 3. Verifies that retriggerOnApplyWindowInsets() is NOT called when switching between
        // non-NTP tabs.
        clearInvocations(mInsetObserver);
        Tab regularTab2 = Mockito.mock(Tab.class);
        when(regularTab2.getUrl()).thenReturn(JUnitTestGURLs.URL_2);
        when(regularTab2.isNativePage()).thenReturn(false);
        when(regularTab2.getUserDataHost()).thenReturn(new org.chromium.base.UserDataHost());
        mEdgeToEdgeControllerImpl.onTabSwitched(regularTab2);
        verify(mInsetObserver, never()).retriggerOnApplyWindowInsets();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.EDGE_TO_EDGE_TOP_INSET)
    public void testOnTabSwitched_Top_NullTab() {
        mEdgeToEdgeControllerImpl.onTabSwitched(null);
        assertFalse(mEdgeToEdgeControllerImpl.isDrawingToTopEdge());
    }

    @Test
    public void testConstructor_Top_RetriggerOnApplyWindowInsets() {
        verify(mInsetObserver, Mockito.atLeastOnce()).retriggerOnApplyWindowInsets();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.EDGE_TO_EDGE_TOP_INSET)
    public void testDestroy_Top_UnregistersListeners() {
        NtpCustomizationConfigManager configManager = NtpCustomizationConfigManager.getInstance();
        assertEquals(1, configManager.getListenersSizeForTesting());

        mEdgeToEdgeControllerImpl.destroy();
        verify(mInsetObserver).removeInsetsConsumer(any());
        assertEquals(0, configManager.getListenersSizeForTesting());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.EDGE_TO_EDGE_TOP_INSET)
    public void testAddAndRemoveObservers_Top() {
        TopInsetProvider.Observer observer = Mockito.mock(TopInsetProvider.Observer.class);
        mEdgeToEdgeControllerImpl.addObserver(observer);
        mEdgeToEdgeControllerImpl.setConsumeTopInsetForTesting(true);
        assertTrue(mEdgeToEdgeControllerImpl.isDrawingToTopEdge());
        mEdgeToEdgeControllerImpl.removeObserver(observer);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.EDGE_TO_EDGE_TOP_INSET)
    public void testLayoutStateProviderAvailable_Delayed() {
        mEdgeToEdgeControllerImpl.onStartedShowing(LayoutType.BROWSING);
        assertFalse(mEdgeToEdgeControllerImpl.isDrawingToTopEdge());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.EDGE_TO_EDGE_TOP_INSET)
    public void testLayoutStateProviderAvailable_Immediate() {
        mEdgeToEdgeControllerImpl.onFinishedShowing(LayoutType.HUB);
        mEdgeToEdgeControllerImpl.onFinishedHiding(LayoutType.HUB);
        assertFalse(mEdgeToEdgeControllerImpl.isDrawingToTopEdge());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.EDGE_TO_EDGE_TOP_INSET)
    public void testOnFinishedHiding_HubToNtpTransition() {
        when(mTab.isNativePage()).thenReturn(true);
        when(mTab.getUrl()).thenReturn(JUnitTestGURLs.NTP_URL);
        mEdgeToEdgeControllerImpl.onFinishedShowing(LayoutType.HUB);
        mEdgeToEdgeControllerImpl.onTabSwitched(mTab);
        clearInvocations(mInsetObserver);

        mEdgeToEdgeControllerImpl.onFinishedHiding(LayoutType.HUB);
        verify(mInsetObserver).retriggerOnApplyWindowInsets();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.EDGE_TO_EDGE_TOP_INSET)
    public void testOnFinishedHiding_HubToWebPageTransition() {
        when(mTab.isNativePage()).thenReturn(false);
        when(mTab.getUrl()).thenReturn(JUnitTestGURLs.EXAMPLE_URL);
        mEdgeToEdgeControllerImpl.onFinishedShowing(LayoutType.HUB);
        mEdgeToEdgeControllerImpl.onTabSwitched(mTab);
        clearInvocations(mInsetObserver);

        mEdgeToEdgeControllerImpl.onFinishedHiding(LayoutType.HUB);
        verify(mInsetObserver).retriggerOnApplyWindowInsets();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.EDGE_TO_EDGE_TOP_INSET)
    public void testOnContentChanged_NavigateFromNtpToWebPage_RestoresTopInsets() {
        // 1. Start on NTP, which consumes top inset (isDrawingToTopEdge == true).
        when(mTab.isNativePage()).thenReturn(true);
        when(mTab.getNativePage()).thenReturn(mKeyNativePage);
        when(mKeyNativePage.supportsEdgeToEdgeOnTop()).thenReturn(true);
        mEdgeToEdgeControllerImpl.onTabSwitched(mTab);
        mEdgeToEdgeControllerImpl.handleWindowInsets(mView, SYSTEM_BARS_WINDOW_INSETS);

        assertTrue(
                "Should be drawing to top edge on NTP",
                mEdgeToEdgeControllerImpl.isDrawingToTopEdge());
        verify(mTopInsetObserver, atLeastOnce()).onToEdgeChange(eq(TOP_INSET), eq(true), anyInt());

        clearInvocations(mTopInsetObserver);

        // 2. Simulate navigating away from NTP to a standard webpage within the same tab.
        when(mTab.isNativePage()).thenReturn(false);
        when(mTab.getNativePage()).thenReturn(null);
        mEdgeToEdgeControllerImpl.getTabObserverForTesting().onContentChanged(mTab);
        mEdgeToEdgeControllerImpl.handleWindowInsets(mView, SYSTEM_BARS_WINDOW_INSETS);

        assertFalse(
                "Should no longer be drawing to top edge after navigating away from NTP",
                mEdgeToEdgeControllerImpl.isDrawingToTopEdge());
        verify(mTopInsetObserver, atLeastOnce()).onToEdgeChange(eq(TOP_INSET), eq(false), anyInt());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.EDGE_TO_EDGE_TOP_INSET)
    public void testOnContentChanged_NavigateFromWebPageToNtp_ConsumesTopInsets() {
        // 1. Start on a regular web page that does not draw to top edge.
        when(mTab.isNativePage()).thenReturn(false);
        when(mTab.getNativePage()).thenReturn(null);
        mTabProvider.set(mTab);
        mEdgeToEdgeControllerImpl.handleWindowInsets(mView, SYSTEM_BARS_WINDOW_INSETS);

        assertFalse(mEdgeToEdgeControllerImpl.isDrawingToTopEdge());
        clearInvocations(mTopInsetObserver);
        clearInvocations(mInsetObserver);

        // 2. Navigate to an NTP with custom background within the same tab.
        when(mTab.isNativePage()).thenReturn(true);
        when(mTab.getNativePage()).thenReturn(mKeyNativePage);
        when(mKeyNativePage.supportsEdgeToEdgeOnTop()).thenReturn(true);
        mEdgeToEdgeControllerImpl.getTabObserverForTesting().onContentChanged(mTab);

        verify(mInsetObserver).retriggerOnApplyWindowInsets();
        assertTrue(
                "Should be drawing to top edge after navigating to NTP",
                mEdgeToEdgeControllerImpl.isDrawingToTopEdge());

        WindowInsetsCompat result =
                mEdgeToEdgeControllerImpl.handleWindowInsets(mView, SYSTEM_BARS_WINDOW_INSETS);
        assertEquals(Insets.NONE, result.getInsets(WindowInsetsCompat.Type.statusBars()));
        verify(mTopInsetObserver, atLeastOnce()).onToEdgeChange(eq(TOP_INSET), eq(true), anyInt());
    }

    @Test
    @EnableFeatures(EDGE_TO_EDGE_TOP_INSET_REFACTOR_ONLY)
    public void
            testOnContentChanged_NavigateFromNtpToWebPage_WithThreeButtonNav_RestoresTopInsets() {
        EdgeToEdgeUtils.setHas3ButtonNavBarForTesting(true);

        // 1. Start on NTP with 3-button nav enabled.
        when(mTab.isNativePage()).thenReturn(true);
        when(mTab.getNativePage()).thenReturn(mKeyNativePage);
        when(mKeyNativePage.supportsEdgeToEdgeOnTop()).thenReturn(true);
        mEdgeToEdgeControllerImpl.onTabSwitched(mTab);
        mEdgeToEdgeControllerImpl.handleWindowInsets(mView, SYSTEM_BARS_WINDOW_INSETS);

        assertTrue(
                "Should be drawing to top edge on NTP even with 3-button nav",
                mEdgeToEdgeControllerImpl.isDrawingToTopEdge());
        assertEquals(0, mEdgeToEdgeControllerImpl.getAppliedContentViewPaddingForTesting().top);

        clearInvocations(mTopInsetObserver);

        // 2. Simulate navigating away from NTP to a standard webpage within the same tab.
        when(mTab.isNativePage()).thenReturn(false);
        when(mTab.getNativePage()).thenReturn(null);
        mEdgeToEdgeControllerImpl.getTabObserverForTesting().onContentChanged(mTab);
        mEdgeToEdgeControllerImpl.handleWindowInsets(mView, SYSTEM_BARS_WINDOW_INSETS);

        assertFalse(
                "Should restore top scalp after navigating from NTP even with 3-button nav",
                mEdgeToEdgeControllerImpl.isDrawingToTopEdge());
        verify(mTopInsetObserver, atLeastOnce()).onToEdgeChange(eq(TOP_INSET), eq(false), anyInt());
        assertEquals(
                TOP_INSET, mEdgeToEdgeControllerImpl.getAppliedContentViewPaddingForTesting().top);
    }

    @Test
    @EnableFeatures(EDGE_TO_EDGE_TOP_INSET_REFACTOR_ONLY)
    public void testOnContentChanged_NavigateFromWebPageToNtp_WithThreeButtonNav_DrawsTopEdge() {
        EdgeToEdgeUtils.setHas3ButtonNavBarForTesting(true);

        // 1. Start on standard webpage with 3-button nav enabled.
        when(mTab.isNativePage()).thenReturn(false);
        when(mTab.getNativePage()).thenReturn(null);
        mEdgeToEdgeControllerImpl.onTabSwitched(mTab);
        mEdgeToEdgeControllerImpl.handleWindowInsets(mView, SYSTEM_BARS_WINDOW_INSETS);

        assertFalse(
                "Should not be drawing to top edge on standard webpage",
                mEdgeToEdgeControllerImpl.isDrawingToTopEdge());
        assertEquals(
                TOP_INSET, mEdgeToEdgeControllerImpl.getAppliedContentViewPaddingForTesting().top);

        clearInvocations(mTopInsetObserver);

        // 2. Simulate navigating from standard webpage to NTP within the same tab.
        when(mTab.isNativePage()).thenReturn(true);
        when(mTab.getNativePage()).thenReturn(mKeyNativePage);
        when(mKeyNativePage.supportsEdgeToEdgeOnTop()).thenReturn(true);
        mEdgeToEdgeControllerImpl.getTabObserverForTesting().onContentChanged(mTab);
        mEdgeToEdgeControllerImpl.handleWindowInsets(mView, SYSTEM_BARS_WINDOW_INSETS);

        assertTrue(
                "Should draw to top edge after navigating to NTP on 3-button nav",
                mEdgeToEdgeControllerImpl.isDrawingToTopEdge());
        verify(mTopInsetObserver, atLeastOnce()).onToEdgeChange(eq(TOP_INSET), eq(true), anyInt());
        assertEquals(0, mEdgeToEdgeControllerImpl.getAppliedContentViewPaddingForTesting().top);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.EDGE_TO_EDGE_TOP_INSET)
    public void testThreeButtonNav_OnNtpTab_DrawsTopEdgeAndPreservesBottomNavBar() {
        EdgeToEdgeUtils.setHas3ButtonNavBarForTesting(true);

        when(mTab.isNativePage()).thenReturn(true);
        when(mTab.getNativePage()).thenReturn(mKeyNativePage);
        when(mKeyNativePage.supportsEdgeToEdgeOnTop()).thenReturn(true);
        mEdgeToEdgeControllerImpl.onTabSwitched(mTab);

        WindowInsetsCompat result =
                mEdgeToEdgeControllerImpl.handleWindowInsets(mView, SYSTEM_BARS_WINDOW_INSETS);

        assertTrue(
                "Should be drawing to top edge on NTP with 3-button nav",
                mEdgeToEdgeControllerImpl.isDrawingToTopEdge());
        assertFalse(
                "Should not be drawing to bottom edge with 3-button nav",
                mEdgeToEdgeControllerImpl.isDrawingToEdge());
        assertEquals(Insets.NONE, result.getInsets(WindowInsetsCompat.Type.statusBars()));
        assertEquals(
                BOTTOM_INSET, result.getInsets(WindowInsetsCompat.Type.navigationBars()).bottom);
        verify(mTopInsetObserver, atLeastOnce()).onToEdgeChange(eq(TOP_INSET), eq(true), anyInt());
    }

    @Test
    @EnableFeatures(EDGE_TO_EDGE_TOP_INSET_REFACTOR_ONLY)
    public void testOnTabSwitched_FromWebPageToNtp_WithThreeButtonNav_DrawsTopEdge() {
        EdgeToEdgeUtils.setHas3ButtonNavBarForTesting(true);

        // 1. Start on standard webpage with 3-button nav.
        when(mTab.isNativePage()).thenReturn(false);
        when(mTab.getNativePage()).thenReturn(null);
        mEdgeToEdgeControllerImpl.onTabSwitched(mTab);
        WindowInsetsCompat webResult =
                mEdgeToEdgeControllerImpl.handleWindowInsets(mView, SYSTEM_BARS_WINDOW_INSETS);

        assertFalse(
                "Should not draw to top edge on regular web page",
                mEdgeToEdgeControllerImpl.isDrawingToTopEdge());
        assertNotEquals(Insets.NONE, webResult.getInsets(WindowInsetsCompat.Type.statusBars()));
        assertEquals(
                TOP_INSET, mEdgeToEdgeControllerImpl.getAppliedContentViewPaddingForTesting().top);

        clearInvocations(mTopInsetObserver);

        // 2. Switch to NTP with 3-button nav.
        when(mTab.isNativePage()).thenReturn(true);
        when(mTab.getNativePage()).thenReturn(mKeyNativePage);
        when(mKeyNativePage.supportsEdgeToEdgeOnTop()).thenReturn(true);
        mEdgeToEdgeControllerImpl.onTabSwitched(mTab);
        WindowInsetsCompat ntpResult =
                mEdgeToEdgeControllerImpl.handleWindowInsets(mView, SYSTEM_BARS_WINDOW_INSETS);

        assertTrue(
                "Should draw to top edge after switching to NTP with 3-button nav",
                mEdgeToEdgeControllerImpl.isDrawingToTopEdge());
        assertEquals(Insets.NONE, ntpResult.getInsets(WindowInsetsCompat.Type.statusBars()));
        verify(mTopInsetObserver, atLeastOnce()).onToEdgeChange(eq(TOP_INSET), eq(true), anyInt());
        assertEquals(0, mEdgeToEdgeControllerImpl.getAppliedContentViewPaddingForTesting().top);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.EDGE_TO_EDGE_TOP_INSET)
    public void testDynamicNavModeSwitch_GestureToThreeButton_OnNtp_PreservesTopEdge() {
        // 1. Start in gesture navigation mode on NTP.
        EdgeToEdgeUtils.setHas3ButtonNavBarForTesting(false);
        when(mTab.isNativePage()).thenReturn(true);
        when(mTab.getNativePage()).thenReturn(mKeyNativePage);
        when(mKeyNativePage.supportsEdgeToEdgeOnTop()).thenReturn(true);
        mEdgeToEdgeControllerImpl.onTabSwitched(mTab);
        mEdgeToEdgeControllerImpl.handleWindowInsets(mView, SYSTEM_BARS_WINDOW_INSETS);

        assertTrue(
                "Should be drawing to top edge on NTP in gesture nav",
                mEdgeToEdgeControllerImpl.isDrawingToTopEdge());

        // 2. Switch to 3-button nav dynamically.
        EdgeToEdgeUtils.setHas3ButtonNavBarForTesting(true);
        WindowInsetsCompat result =
                mEdgeToEdgeControllerImpl.handleWindowInsets(mView, SYSTEM_BARS_WINDOW_INSETS);

        assertTrue(
                "Top edge should remain active on NTP after switching to 3-button nav",
                mEdgeToEdgeControllerImpl.isDrawingToTopEdge());
        assertEquals(Insets.NONE, result.getInsets(WindowInsetsCompat.Type.statusBars()));
        assertEquals(
                BOTTOM_INSET, result.getInsets(WindowInsetsCompat.Type.navigationBars()).bottom);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.EDGE_TO_EDGE_TOP_INSET)
    public void
            testDynamicNavModeSwitch_ThreeButtonToGesture_OnNtp_PreservesTopEdgeAndDrawsBottom() {
        // 1. Start in 3-button navigation mode on NTP.
        EdgeToEdgeUtils.setHas3ButtonNavBarForTesting(true);
        when(mTab.isNativePage()).thenReturn(true);
        when(mTab.getNativePage()).thenReturn(mKeyNativePage);
        when(mKeyNativePage.supportsEdgeToEdgeOnTop()).thenReturn(true);
        mEdgeToEdgeControllerImpl.onTabSwitched(mTab);
        mEdgeToEdgeControllerImpl.handleWindowInsets(mView, SYSTEM_BARS_WINDOW_INSETS);

        assertTrue(
                "Should be drawing to top edge on NTP in 3-button nav",
                mEdgeToEdgeControllerImpl.isDrawingToTopEdge());
        assertFalse(
                "Should not be drawing to bottom edge in 3-button nav",
                mEdgeToEdgeControllerImpl.isDrawingToEdge());

        // 2. Switch to gesture nav dynamically.
        EdgeToEdgeUtils.setHas3ButtonNavBarForTesting(false);
        when(mInsetObserver.hasSeenNonZeroNavigationBarInsets()).thenReturn(true);
        WindowInsetsCompat result =
                mEdgeToEdgeControllerImpl.handleWindowInsets(mView, SYSTEM_BARS_WINDOW_INSETS);

        assertTrue(
                "Top edge should remain active on NTP after switching to gesture nav",
                mEdgeToEdgeControllerImpl.isDrawingToTopEdge());
        assertTrue(
                "Bottom edge should become active after switching to gesture nav",
                mEdgeToEdgeControllerImpl.isDrawingToEdge());
        assertEquals(Insets.NONE, result.getInsets(WindowInsetsCompat.Type.statusBars()));
        assertEquals(Insets.NONE, result.getInsets(WindowInsetsCompat.Type.navigationBars()));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.EDGE_TO_EDGE_TOP_INSET)
    public void testTopInsetProviderObserver() {
        verify(mTopInsetObserver, atLeastOnce())
                .onToEdgeChange(eq(TOP_INSET), anyBoolean(), anyInt());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.EDGE_TO_EDGE_TOP_INSET)
    public void testTopInsetOnNtpTab() {
        when(mTab.isNativePage()).thenReturn(true);
        NativePage nativePage = Mockito.mock(NativePage.class);
        when(mTab.getNativePage()).thenReturn(nativePage);
        when(nativePage.supportsEdgeToEdgeOnTop()).thenReturn(true);

        mTabProvider.set(mTab);
        assertTrue(mEdgeToEdgeControllerImpl.isDrawingToTopEdge());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.EDGE_TO_EDGE_TOP_INSET)
    public void testTopInset_CustomizedBackgroundNtp_ConsumesStatusBars() {
        when(mTab.isNativePage()).thenReturn(true);
        NativePage nativePage = Mockito.mock(NativePage.class);
        when(mTab.getNativePage()).thenReturn(nativePage);
        when(nativePage.supportsEdgeToEdgeOnTop()).thenReturn(true);

        mTabProvider.set(mTab);
        assertTrue(mEdgeToEdgeControllerImpl.isDrawingToTopEdge());

        WindowInsetsCompat result =
                mEdgeToEdgeControllerImpl.handleWindowInsets(mView, SYSTEM_BARS_WINDOW_INSETS);
        assertEquals(Insets.NONE, result.getInsets(WindowInsetsCompat.Type.statusBars()));
        assertEquals(Insets.NONE, result.getInsets(WindowInsetsCompat.Type.captionBar()));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.EDGE_TO_EDGE_TOP_INSET)
    public void testTopInsetOnNonNtpTab() {
        when(mTab.isNativePage()).thenReturn(false);
        mTabProvider.set(mTab);
        assertFalse(mEdgeToEdgeControllerImpl.isDrawingToTopEdge());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.EDGE_TO_EDGE_TOP_INSET)
    public void testTopInset_NewNtpTabCreation_DrawsToTopEdge() {
        // When a new tab is created with NTP URL, isNativePage() is temporarily false
        // before NativePage is initialized, but top E2E should still be supported if
        // a custom background is active.
        NtpCustomizationConfigManager.getInstance()
                .setBackgroundTypeForTesting(NtpBackgroundType.IMAGE_FROM_DISK);
        Tab tab =
                createMockTab(
                        JUnitTestGURLs.NTP_URL,
                        /* isNativePage= */ false,
                        /* supportsTopEdgeToEdge= */ false);

        mTabProvider.set(tab);
        assertTrue(mEdgeToEdgeControllerImpl.isDrawingToTopEdge());
    }

    @Test
    @Config(qualifiers = "xlarge")
    @EnableFeatures(ChromeFeatureList.EDGE_TO_EDGE_TOP_INSET)
    public void testTopInset_NewNtpTabCreation_OnTablet_DoesNotDrawToTopEdge() {
        assertTrue(DeviceFormFactor.isNonMultiDisplayContextOnTablet(mActivity));
        NtpCustomizationConfigManager.getInstance()
                .setBackgroundTypeForTesting(NtpBackgroundType.IMAGE_FROM_DISK);
        Tab tab =
                createMockTab(
                        JUnitTestGURLs.NTP_URL,
                        /* isNativePage= */ false,
                        /* supportsTopEdgeToEdge= */ false);

        mTabProvider.set(tab);
        assertFalse(
                "Tablets do not support top edge-to-edge, even for pending NTP with custom"
                        + " background.",
                mEdgeToEdgeControllerImpl.isDrawingToTopEdge());
    }

    @Test
    @EnableFeatures(EDGE_TO_EDGE_TOP_INSET_REFACTOR_ONLY)
    public void testTopInset_WebPage_PreservesStatusBars() {
        Tab tab =
                createMockTab(
                        JUnitTestGURLs.URL_1,
                        /* isNativePage= */ false,
                        /* supportsTopEdgeToEdge= */ false);
        mTabProvider.set(tab);
        assertFalse(mEdgeToEdgeControllerImpl.isDrawingToTopEdge());

        WindowInsetsCompat result =
                mEdgeToEdgeControllerImpl.handleWindowInsets(mView, SYSTEM_BARS_WINDOW_INSETS);
        assertNotEquals(Insets.NONE, result.getInsets(WindowInsetsCompat.Type.statusBars()));
    }

    @Test
    @EnableFeatures(EDGE_TO_EDGE_TOP_INSET_WITH_TOP_E2E)
    public void testTopEdgeToEdge_AlwaysConsumesTopInsets() {
        Tab webTab =
                createMockTab(
                        JUnitTestGURLs.URL_1,
                        /* isNativePage= */ false,
                        /* supportsTopEdgeToEdge= */ false);
        mTabProvider.set(webTab);
        assertFalse(mEdgeToEdgeControllerImpl.isDrawingToTopEdge());
        assertEquals(TOP_INSET, mEdgeToEdgeControllerImpl.getSystemTopInsetPx());

        WindowInsetsCompat result =
                mEdgeToEdgeControllerImpl.handleWindowInsets(mView, SYSTEM_BARS_WINDOW_INSETS);
        assertEquals(Insets.NONE, result.getInsets(WindowInsetsCompat.Type.statusBars()));
        assertEquals(Insets.NONE, result.getInsets(WindowInsetsCompat.Type.captionBar()));
        assertEquals(0, mEdgeToEdgeControllerImpl.getAppliedContentViewPaddingForTesting().top);
    }

    @Test
    @EnableFeatures(EDGE_TO_EDGE_TOP_INSET_WITH_TOP_E2E)
    public void testTopEdgeToEdge_WebPage_ViewportFitChanged() {
        when(mLayoutManager.getActiveLayoutType()).thenReturn(LayoutType.BROWSING);
        when(mTab.isNativePage()).thenReturn(false);
        mTabProvider.set(mTab);
        assertFalse(mEdgeToEdgeControllerImpl.isDrawingToTopEdge());
        clearInvocations(mInsetObserver, mTopInsetObserver, mChangeObserver);

        mEdgeToEdgeControllerImpl.getWebContentsObserver().viewportFitChanged(ViewportFit.COVER);
        assertTrue(mEdgeToEdgeControllerImpl.isDrawingToTopEdge());
        verify(mInsetObserver).retriggerOnApplyWindowInsets();
        verify(mTopInsetObserver, atLeastOnce()).onToEdgeChange(eq(TOP_INSET), eq(true), anyInt());
        verify(mChangeObserver, atLeastOnce())
                .onToEdgeChange(eq(BOTTOM_INSET), anyBoolean(), anyBoolean());
        clearInvocations(mInsetObserver, mTopInsetObserver, mChangeObserver);

        // Showing and hiding the status indicator should temporarily disable and then restore
        // top edge-to-edge without losing mIsPageOptedIntoTopEdgeToEdge.
        mEdgeToEdgeControllerImpl.setStatusIndicatorVisible(true);
        assertFalse(mEdgeToEdgeControllerImpl.isDrawingToTopEdge());
        verify(mChangeObserver, atLeastOnce())
                .onToEdgeChange(eq(BOTTOM_INSET), anyBoolean(), anyBoolean());
        clearInvocations(mChangeObserver);
        mEdgeToEdgeControllerImpl.setStatusIndicatorVisible(false);
        assertTrue(mEdgeToEdgeControllerImpl.isDrawingToTopEdge());
        verify(mChangeObserver, atLeastOnce())
                .onToEdgeChange(eq(BOTTOM_INSET), anyBoolean(), anyBoolean());
        clearInvocations(mInsetObserver, mTopInsetObserver, mChangeObserver);

        mEdgeToEdgeControllerImpl.getWebContentsObserver().viewportFitChanged(ViewportFit.AUTO);
        assertFalse(mEdgeToEdgeControllerImpl.isDrawingToTopEdge());
        verify(mInsetObserver).retriggerOnApplyWindowInsets();
        verify(mTopInsetObserver, atLeastOnce()).onToEdgeChange(eq(TOP_INSET), eq(false), anyInt());
        verify(mChangeObserver, atLeastOnce())
                .onToEdgeChange(eq(BOTTOM_INSET), anyBoolean(), anyBoolean());
        clearInvocations(mInsetObserver, mTopInsetObserver, mChangeObserver);

        mEdgeToEdgeControllerImpl
                .getWebContentsObserver()
                .viewportFitChanged(ViewportFit.COVER_FORCED_BY_USER_AGENT);
        assertTrue(mEdgeToEdgeControllerImpl.isDrawingToTopEdge());
        verify(mInsetObserver).retriggerOnApplyWindowInsets();
        verify(mTopInsetObserver, atLeastOnce()).onToEdgeChange(eq(TOP_INSET), eq(true), anyInt());
        verify(mChangeObserver, atLeastOnce())
                .onToEdgeChange(eq(BOTTOM_INSET), anyBoolean(), anyBoolean());
        clearInvocations(mInsetObserver, mTopInsetObserver, mChangeObserver);

        mEdgeToEdgeControllerImpl.getWebContentsObserver().viewportFitChanged(ViewportFit.CONTAIN);
        assertFalse(mEdgeToEdgeControllerImpl.isDrawingToTopEdge());
        verify(mInsetObserver).retriggerOnApplyWindowInsets();
        verify(mTopInsetObserver, atLeastOnce()).onToEdgeChange(eq(TOP_INSET), eq(false), anyInt());
        verify(mChangeObserver, atLeastOnce())
                .onToEdgeChange(eq(BOTTOM_INSET), anyBoolean(), anyBoolean());
    }

    @Test
    @EnableFeatures(EDGE_TO_EDGE_TOP_INSET_WITH_TOP_E2E)
    public void testTopEdgeToEdge_WebPage_AlwaysDrawWebEdgeToEdgeForTesting() {
        EdgeToEdgeUtils.setAlwaysDrawWebEdgeToEdgeForTesting(true);
        when(mTab.isNativePage()).thenReturn(false);
        mTabProvider.set(mTab);
        assertTrue(mEdgeToEdgeControllerImpl.isDrawingToTopEdge());
    }

    @Test
    @EnableFeatures(EDGE_TO_EDGE_TOP_INSET_REFACTOR_ONLY)
    public void testTopEdgeToEdge_RefactorOnly_WebPageDoesNotDrawToTopEdge() {
        when(mTab.isNativePage()).thenReturn(false);
        mTabProvider.set(mTab);
        assertFalse(mEdgeToEdgeControllerImpl.isDrawingToTopEdge());
        clearInvocations(mInsetObserver);

        mEdgeToEdgeControllerImpl.getWebContentsObserver().viewportFitChanged(ViewportFit.COVER);
        assertFalse(mEdgeToEdgeControllerImpl.isDrawingToTopEdge());
        verify(mInsetObserver, never()).retriggerOnApplyWindowInsets();
    }

    @Test
    @EnableFeatures(EDGE_TO_EDGE_TOP_INSET_WITH_TOP_E2E)
    public void testTopEdgeToEdge_WebPage_ThreeButtonNav_DrawsTopEdge() {
        EdgeToEdgeUtils.setHas3ButtonNavBarForTesting(true);
        when(mTab.isNativePage()).thenReturn(false);
        mTabProvider.set(mTab);
        assertFalse(mEdgeToEdgeControllerImpl.isDrawingToTopEdge());
        clearInvocations(mTopInsetObserver, mChangeObserver);

        mEdgeToEdgeControllerImpl.getWebContentsObserver().viewportFitChanged(ViewportFit.COVER);
        assertTrue(mEdgeToEdgeControllerImpl.isDrawingToTopEdge());
        assertFalse(mEdgeToEdgeControllerImpl.isDrawingToEdge());
        verify(mTopInsetObserver, atLeastOnce()).onToEdgeChange(eq(TOP_INSET), eq(true), anyInt());
        verify(mChangeObserver, atLeastOnce())
                .onToEdgeChange(eq(BOTTOM_INSET), eq(false), eq(false));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.EDGE_TO_EDGE_TOP_INSET)
    public void testTopInset_SwitchingBetweenWebPages_DoesNotRetriggerInsets() {
        // Web page 1: Does not consume top insets.
        Tab tab1 =
                createMockTab(
                        JUnitTestGURLs.URL_1,
                        /* isNativePage= */ false,
                        /* supportsTopEdgeToEdge= */ false);
        mEdgeToEdgeControllerImpl.onTabSwitched(tab1);
        assertFalse(mEdgeToEdgeControllerImpl.isDrawingToTopEdge());

        clearInvocations(mInsetObserver);

        // Web page 2: Also does not consume top insets, so insets should not be retriggered.
        Tab tab2 =
                createMockTab(
                        JUnitTestGURLs.URL_2,
                        /* isNativePage= */ false,
                        /* supportsTopEdgeToEdge= */ false);
        mEdgeToEdgeControllerImpl.onTabSwitched(tab2);
        assertFalse(mEdgeToEdgeControllerImpl.isDrawingToTopEdge());
        verify(mInsetObserver, never()).retriggerOnApplyWindowInsets();
    }

    @Test
    @EnableFeatures(EDGE_TO_EDGE_TOP_INSET_REFACTOR_ONLY)
    public void testTopInset_Transition_NtpToWebPage_RetriggersAndPreservesInsets() {
        // Custom theme NTP: draws to top edge & consumes top insets.
        Tab ntpTab =
                createMockTab(
                        JUnitTestGURLs.NTP_URL,
                        /* isNativePage= */ true,
                        /* supportsTopEdgeToEdge= */ true);
        mEdgeToEdgeControllerImpl.onTabSwitched(ntpTab);
        assertTrue(mEdgeToEdgeControllerImpl.isDrawingToTopEdge());

        WindowInsetsCompat ntpResult =
                mEdgeToEdgeControllerImpl.handleWindowInsets(mView, SYSTEM_BARS_WINDOW_INSETS);
        assertEquals(Insets.NONE, ntpResult.getInsets(WindowInsetsCompat.Type.statusBars()));
        verify(mTopInsetObserver, atLeastOnce()).onToEdgeChange(eq(TOP_INSET), eq(true), anyInt());

        clearInvocations(mInsetObserver);
        clearInvocations(mTopInsetObserver);

        // Regular web page: does not consume top insets
        Tab webTab =
                createMockTab(
                        JUnitTestGURLs.URL_1,
                        /* isNativePage= */ false,
                        /* supportsTopEdgeToEdge= */ false);
        mEdgeToEdgeControllerImpl.onTabSwitched(webTab);
        assertFalse(mEdgeToEdgeControllerImpl.isDrawingToTopEdge());

        // Insets must be retriggered to restore system bar padding.
        verify(mInsetObserver).retriggerOnApplyWindowInsets();

        // Status bars must NOT be consumed on the web page.
        WindowInsetsCompat webResult =
                mEdgeToEdgeControllerImpl.handleWindowInsets(mView, SYSTEM_BARS_WINDOW_INSETS);
        assertNotEquals(Insets.NONE, webResult.getInsets(WindowInsetsCompat.Type.statusBars()));
        assertEquals(TOP_INSET, webResult.getInsets(WindowInsetsCompat.Type.statusBars()).top);

        verify(mTopInsetObserver, atLeastOnce()).onToEdgeChange(eq(TOP_INSET), eq(false), anyInt());
    }

    @Test
    @EnableFeatures(EDGE_TO_EDGE_TOP_INSET_REFACTOR_ONLY)
    public void testTopInset_Transition_WebPageToNtp_RetriggersAndConsumesInsets() {
        // Regular web page: does not consume top insets
        Tab webTab =
                createMockTab(
                        JUnitTestGURLs.URL_1,
                        /* isNativePage= */ false,
                        /* supportsTopEdgeToEdge= */ false);
        mEdgeToEdgeControllerImpl.onTabSwitched(webTab);
        assertFalse(mEdgeToEdgeControllerImpl.isDrawingToTopEdge());

        WindowInsetsCompat webResult =
                mEdgeToEdgeControllerImpl.handleWindowInsets(mView, SYSTEM_BARS_WINDOW_INSETS);
        assertNotEquals(Insets.NONE, webResult.getInsets(WindowInsetsCompat.Type.statusBars()));

        clearInvocations(mInsetObserver);
        clearInvocations(mTopInsetObserver);

        // Custom theme NTP: draws to top edge & consumes top insets.
        Tab ntpTab =
                createMockTab(
                        JUnitTestGURLs.NTP_URL,
                        /* isNativePage= */ true,
                        /* supportsTopEdgeToEdge= */ true);
        mEdgeToEdgeControllerImpl.onTabSwitched(ntpTab);
        assertTrue(mEdgeToEdgeControllerImpl.isDrawingToTopEdge());

        // Insets must be retriggered so NTP can consume status bar insets.
        verify(mInsetObserver).retriggerOnApplyWindowInsets();

        WindowInsetsCompat ntpResult =
                mEdgeToEdgeControllerImpl.handleWindowInsets(mView, SYSTEM_BARS_WINDOW_INSETS);
        assertEquals(Insets.NONE, ntpResult.getInsets(WindowInsetsCompat.Type.statusBars()));
        assertEquals(Insets.NONE, ntpResult.getInsets(WindowInsetsCompat.Type.captionBar()));

        verify(mTopInsetObserver, atLeastOnce()).onToEdgeChange(eq(TOP_INSET), eq(true), anyInt());
    }

    @Test
    @EnableFeatures(EDGE_TO_EDGE_TOP_INSET_REFACTOR_ONLY)
    public void testTopInset_Transition_NtpDefaultToCustomized_RetriggersAndConsumesInsets() {
        // Default NTP: does not consume top insets.
        Tab defaultNtpTab =
                createMockTab(
                        JUnitTestGURLs.NTP_URL,
                        /* isNativePage= */ true,
                        /* supportsTopEdgeToEdge= */ false);
        mEdgeToEdgeControllerImpl.onTabSwitched(defaultNtpTab);
        assertFalse(mEdgeToEdgeControllerImpl.isDrawingToTopEdge());

        WindowInsetsCompat defaultResult =
                mEdgeToEdgeControllerImpl.handleWindowInsets(mView, SYSTEM_BARS_WINDOW_INSETS);
        assertNotEquals(Insets.NONE, defaultResult.getInsets(WindowInsetsCompat.Type.statusBars()));

        clearInvocations(mInsetObserver);
        clearInvocations(mTopInsetObserver);

        // Custom theme NTP: draws to top edge & consumes top insets.
        Tab customNtpTab =
                createMockTab(
                        JUnitTestGURLs.NTP_URL,
                        /* isNativePage= */ true,
                        /* supportsTopEdgeToEdge= */ true);
        mEdgeToEdgeControllerImpl.onTabSwitched(customNtpTab);
        assertTrue(mEdgeToEdgeControllerImpl.isDrawingToTopEdge());

        verify(mInsetObserver).retriggerOnApplyWindowInsets();

        WindowInsetsCompat customResult =
                mEdgeToEdgeControllerImpl.handleWindowInsets(mView, SYSTEM_BARS_WINDOW_INSETS);
        assertEquals(Insets.NONE, customResult.getInsets(WindowInsetsCompat.Type.statusBars()));
        verify(mTopInsetObserver, atLeastOnce()).onToEdgeChange(eq(TOP_INSET), eq(true), anyInt());
    }

    @Test
    @EnableFeatures(EDGE_TO_EDGE_TOP_INSET_REFACTOR_ONLY)
    public void testTopInset_Transition_NtpCustomizedToDefault_RetriggersAndPreservesInsets() {
        // Custom theme NTP: draws to top edge & consumes top insets.
        Tab customNtpTab =
                createMockTab(
                        JUnitTestGURLs.NTP_URL,
                        /* isNativePage= */ true,
                        /* supportsTopEdgeToEdge= */ true);
        mEdgeToEdgeControllerImpl.onTabSwitched(customNtpTab);
        assertTrue(mEdgeToEdgeControllerImpl.isDrawingToTopEdge());

        clearInvocations(mInsetObserver);
        clearInvocations(mTopInsetObserver);

        // Default NTP: does not consume top insets.
        Tab defaultNtpTab =
                createMockTab(
                        JUnitTestGURLs.NTP_URL,
                        /* isNativePage= */ true,
                        /* supportsTopEdgeToEdge= */ false);
        mEdgeToEdgeControllerImpl.onTabSwitched(defaultNtpTab);
        assertFalse(mEdgeToEdgeControllerImpl.isDrawingToTopEdge());

        verify(mInsetObserver).retriggerOnApplyWindowInsets();

        WindowInsetsCompat defaultResult =
                mEdgeToEdgeControllerImpl.handleWindowInsets(mView, SYSTEM_BARS_WINDOW_INSETS);
        assertNotEquals(Insets.NONE, defaultResult.getInsets(WindowInsetsCompat.Type.statusBars()));
        assertEquals(TOP_INSET, defaultResult.getInsets(WindowInsetsCompat.Type.statusBars()).top);

        verify(mTopInsetObserver, atLeastOnce()).onToEdgeChange(eq(TOP_INSET), eq(false), anyInt());
    }

    @Test
    @EnableFeatures(EDGE_TO_EDGE_TOP_INSET_REFACTOR_ONLY)
    public void testTopInset_TabSwitcher_PreservesStatusBars() {
        mEdgeToEdgeControllerImpl.onFinishedShowing(LayoutType.HUB);
        assertFalse(mEdgeToEdgeControllerImpl.isDrawingToTopEdge());

        WindowInsetsCompat result =
                mEdgeToEdgeControllerImpl.handleWindowInsets(mView, SYSTEM_BARS_WINDOW_INSETS);
        assertNotEquals(Insets.NONE, result.getInsets(WindowInsetsCompat.Type.statusBars()));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.EDGE_TO_EDGE_TOP_INSET)
    public void testTopInset_HubToNtpTransition() {
        // Show Hub
        mEdgeToEdgeControllerImpl.onFinishedShowing(LayoutType.HUB);

        Tab tab =
                createMockTab(
                        JUnitTestGURLs.NTP_URL,
                        /* isNativePage= */ true,
                        /* supportsTopEdgeToEdge= */ true);

        // Switch to NTP tab during Hub layout
        mTabProvider.set(tab);

        clearInvocations(mInsetObserver);

        // Finish hiding Hub
        mEdgeToEdgeControllerImpl.onFinishedHiding(LayoutType.HUB);
        verify(mInsetObserver).retriggerOnApplyWindowInsets();
    }

    private Tab createCustomNtpTab() {
        Tab tab =
                createMockTab(
                        JUnitTestGURLs.NTP_URL,
                        /* isNativePage= */ true,
                        /* supportsTopEdgeToEdge= */ true);
        when(tab.getNativePage().supportsEdgeToEdgeOnBottom()).thenReturn(true);
        return tab;
    }

    private void showHub() {
        when(mLayoutManager.getActiveLayoutType()).thenReturn(LayoutType.HUB);
        mEdgeToEdgeControllerImpl.onStartedShowing(LayoutType.HUB);
        mEdgeToEdgeControllerImpl.onFinishedShowing(LayoutType.HUB);
    }

    private EdgeToEdgeControllerImpl createControllerWithLayoutManagerSupplier(
            SettableMonotonicObservableSupplier<LayoutManager> layoutManagerSupplier) {
        return new EdgeToEdgeControllerImpl(
                mActivity,
                mWindowAndroid,
                mTabProvider,
                mOsWrapper,
                mEdgeToEdgeManager,
                mBrowserControlsStateProvider,
                layoutManagerSupplier,
                mFullscreenManager,
                /* sideUiStateProviderSupplier= */ null);
    }

    private void assertTopEdgeState(boolean isDrawingToTopEdge, MockPadAdjuster padAdjuster) {
        assertEquals(isDrawingToTopEdge, mEdgeToEdgeControllerImpl.isDrawingToTopEdge());
        assertEquals(
                isDrawingToTopEdge, mEdgeToEdgeControllerImpl.tabShouldDrawFullTopEdgeToEdge());
        padAdjuster.checkInsets(
                /* expectedTop= */ isDrawingToTopEdge ? TOP_INSET : 0,
                /* expectedBottom= */ BOTTOM_INSET);
        assertEquals(
                isDrawingToTopEdge ? 0 : TOP_INSET,
                mEdgeToEdgeControllerImpl.getAppliedContentViewPaddingForTesting().top);
    }

    @Test
    @EnableFeatures(EDGE_TO_EDGE_TOP_INSET_REFACTOR_ONLY)
    public void testTopInset_HubToNtpTransition_defersTopEdgeUntilHubHidden() {
        MockPadAdjuster hubPadAdjuster = new MockPadAdjuster();
        mEdgeToEdgeControllerImpl.registerAdjuster(hubPadAdjuster);
        showHub();

        Tab customNtpTab = createCustomNtpTab();
        clearInvocations(mInsetObserver, mTopInsetObserver);

        // Switching to customized NTP while Hub is showing defers top edge-to-edge.
        mTabProvider.set(customNtpTab);
        assertTopEdgeState(/* isDrawingToTopEdge= */ false, hubPadAdjuster);
        verify(mInsetObserver, never()).retriggerOnApplyWindowInsets();

        // Mid-animation inset dispatches also leave status bars unconsumed.
        WindowInsetsCompat midResult =
                mEdgeToEdgeControllerImpl.handleWindowInsets(mView, SYSTEM_BARS_WINDOW_INSETS);
        assertEquals(TOP_INSET, midResult.getInsets(WindowInsetsCompat.Type.statusBars()).top);

        // Finishing Hub hide clears Hub state and applies top edge-to-edge atomically.
        clearInvocations(mInsetObserver, mTopInsetObserver);
        mEdgeToEdgeControllerImpl.onFinishedHiding(LayoutType.HUB);
        verify(mInsetObserver).retriggerOnApplyWindowInsets();
        assertTopEdgeState(/* isDrawingToTopEdge= */ true, hubPadAdjuster);
        verify(mTopInsetObserver, atLeastOnce()).onToEdgeChange(eq(TOP_INSET), eq(true), anyInt());
        assertEquals(
                Insets.NONE,
                mEdgeToEdgeControllerImpl
                        .handleWindowInsets(mView, SYSTEM_BARS_WINDOW_INSETS)
                        .getInsets(WindowInsetsCompat.Type.statusBars()));

        // Subsequent tab switches before onFinishedShowing(BROWSING) update top edge immediately.
        Tab webTab =
                createMockTab(
                        JUnitTestGURLs.URL_1,
                        /* isNativePage= */ false,
                        /* supportsTopEdgeToEdge= */ false);
        mTabProvider.set(webTab);
        assertTopEdgeState(/* isDrawingToTopEdge= */ false, hubPadAdjuster);
        mTabProvider.set(customNtpTab);
        assertTopEdgeState(/* isDrawingToTopEdge= */ true, hubPadAdjuster);
    }

    @Test
    @EnableFeatures(EDGE_TO_EDGE_TOP_INSET_REFACTOR_ONLY)
    public void testTopInset_NtpToHubTransition_suppressesOnStartedShowingAndInterruptedShrink() {
        MockPadAdjuster hubPadAdjuster = new MockPadAdjuster();
        mEdgeToEdgeControllerImpl.registerAdjuster(hubPadAdjuster);
        when(mLayoutManager.getActiveLayoutType()).thenReturn(LayoutType.BROWSING);
        Tab customNtpTab = createCustomNtpTab();
        mTabProvider.set(customNtpTab);
        assertTopEdgeState(/* isDrawingToTopEdge= */ true, hubPadAdjuster);

        // Entering Hub suppresses top edge-to-edge on onStartedShowing before tab clears to null.
        clearInvocations(mInsetObserver, mTopInsetObserver);
        when(mLayoutManager.getActiveLayoutType()).thenReturn(LayoutType.HUB);
        mEdgeToEdgeControllerImpl.onStartedShowing(LayoutType.HUB);
        assertTopEdgeState(/* isDrawingToTopEdge= */ false, hubPadAdjuster);
        verify(mInsetObserver).retriggerOnApplyWindowInsets();
        verify(mTopInsetObserver, atLeastOnce())
                .onToEdgeChange(eq(TOP_INSET), eq(false), eq(LayoutType.HUB));

        // Clearing active tab to null and immediately re-selecting NTP (interrupted shrink before
        // onFinishedShowing(HUB)) must neither retrigger nor prematurely re-enable top E2E.
        clearInvocations(mInsetObserver);
        mTabProvider.set(null);
        mTabProvider.set(customNtpTab);
        verify(mInsetObserver, never()).retriggerOnApplyWindowInsets();
        assertTopEdgeState(/* isDrawingToTopEdge= */ false, hubPadAdjuster);

        // Finishing Hub hide restores top edge-to-edge.
        mEdgeToEdgeControllerImpl.onFinishedHiding(LayoutType.HUB);
        verify(mInsetObserver).retriggerOnApplyWindowInsets();
        assertTopEdgeState(/* isDrawingToTopEdge= */ true, hubPadAdjuster);
    }

    @Test
    @EnableFeatures(EDGE_TO_EDGE_TOP_INSET_REFACTOR_ONLY)
    public void testTopInset_HubStartedShowingBrowsing_activatesTopEdgeWithoutFinishedHiding() {
        MockPadAdjuster hubPadAdjuster = new MockPadAdjuster();
        mEdgeToEdgeControllerImpl.registerAdjuster(hubPadAdjuster);
        showHub();
        mTabProvider.set(createCustomNtpTab());
        assertTopEdgeState(/* isDrawingToTopEdge= */ false, hubPadAdjuster);

        clearInvocations(mInsetObserver, mTopInsetObserver);
        when(mLayoutManager.getActiveLayoutType()).thenReturn(LayoutType.BROWSING);
        mEdgeToEdgeControllerImpl.onStartedShowing(LayoutType.BROWSING);
        verify(mInsetObserver).retriggerOnApplyWindowInsets();
        assertTopEdgeState(/* isDrawingToTopEdge= */ true, hubPadAdjuster);
        verify(mTopInsetObserver, atLeastOnce())
                .onToEdgeChange(eq(TOP_INSET), eq(true), eq(LayoutType.BROWSING));
    }

    @Test
    @EnableFeatures(EDGE_TO_EDGE_TOP_INSET_REFACTOR_ONLY)
    public void testTopInset_ConstructorInitializedInHub_suppressesTopEdgeAndIgnoresDuplicate() {
        mEdgeToEdgeControllerImpl.destroy();
        when(mLayoutManager.getActiveLayoutType()).thenReturn(LayoutType.HUB);
        SettableMonotonicObservableSupplier<LayoutManager> hubLayoutManagerSupplier =
                ObservableSuppliers.createMonotonic();
        hubLayoutManagerSupplier.set(mLayoutManager);
        clearInvocations(mLayoutManager, mInsetObserver);

        mEdgeToEdgeControllerImpl =
                createControllerWithLayoutManagerSupplier(hubLayoutManagerSupplier);
        MockPadAdjuster hubPadAdjuster = new MockPadAdjuster();
        mEdgeToEdgeControllerImpl.registerAdjuster(hubPadAdjuster);

        clearInvocations(mInsetObserver);
        mTabProvider.set(createCustomNtpTab());
        assertTopEdgeState(/* isDrawingToTopEdge= */ false, hubPadAdjuster);
        verify(mInsetObserver, never()).retriggerOnApplyWindowInsets();

        // Exiting Hub before the posted supplier callback runs must not double-register the
        // observer or re-set Hub suppression when the looper drains.
        mEdgeToEdgeControllerImpl.onFinishedHiding(LayoutType.HUB);
        assertTopEdgeState(/* isDrawingToTopEdge= */ true, hubPadAdjuster);
        ShadowLooper.idleMainLooper();
        verify(mLayoutManager, times(1)).addObserver(mEdgeToEdgeControllerImpl);
        mEdgeToEdgeControllerImpl.handleWindowInsets(mView, SYSTEM_BARS_WINDOW_INSETS);
        assertTopEdgeState(/* isDrawingToTopEdge= */ true, hubPadAdjuster);
    }

    @Test
    @EnableFeatures(EDGE_TO_EDGE_TOP_INSET_REFACTOR_ONLY)
    public void testTopInset_DelayedLayoutManagerInHub_suppressesTopEdgeUntilHubHidden() {
        mEdgeToEdgeControllerImpl.destroy();
        SettableMonotonicObservableSupplier<LayoutManager> delayedLayoutManagerSupplier =
                ObservableSuppliers.createMonotonic();
        mEdgeToEdgeControllerImpl =
                createControllerWithLayoutManagerSupplier(delayedLayoutManagerSupplier);
        MockPadAdjuster hubPadAdjuster = new MockPadAdjuster();
        mEdgeToEdgeControllerImpl.registerAdjuster(hubPadAdjuster);

        mTabProvider.set(createCustomNtpTab());
        assertTopEdgeState(/* isDrawingToTopEdge= */ true, hubPadAdjuster);

        // Delivering a LayoutManager already in HUB suppresses top edge-to-edge immediately.
        when(mLayoutManager.getActiveLayoutType()).thenReturn(LayoutType.HUB);
        clearInvocations(mInsetObserver);
        delayedLayoutManagerSupplier.set(mLayoutManager);
        verify(mInsetObserver).retriggerOnApplyWindowInsets();
        assertTopEdgeState(/* isDrawingToTopEdge= */ false, hubPadAdjuster);

        mEdgeToEdgeControllerImpl.onFinishedHiding(LayoutType.HUB);
        assertTopEdgeState(/* isDrawingToTopEdge= */ true, hubPadAdjuster);
    }

    @Test
    @EnableFeatures(EDGE_TO_EDGE_TOP_INSET_WITH_TOP_E2E)
    public void testTopInset_HubShowing_topEdgeToEdge_updatesPadAdjustersAndDefersFullTopEdge() {
        MockPadAdjuster hubPadAdjuster = new MockPadAdjuster();
        mEdgeToEdgeControllerImpl.registerAdjuster(hubPadAdjuster);
        mTabProvider.set(null);
        showHub();
        hubPadAdjuster.checkInsets(
                /* expectedTop= */ TOP_INSET, /* expectedBottom= */ BOTTOM_INSET);

        // Inset changes while Hub has a null active tab still update pad adjusters.
        WindowInsetsCompat landscapeInsets =
                new WindowInsetsCompat.Builder()
                        .setInsets(
                                WindowInsetsCompat.Type.statusBars(),
                                Insets.of(0, TOP_INSET_LANDSCAPE, 0, 0))
                        .setInsets(
                                WindowInsetsCompat.Type.navigationBars(),
                                Insets.of(0, 0, 0, BOTTOM_INSET_LANDSCAPE))
                        .setInsets(WindowInsetsCompat.Type.systemBars(), SYSTEM_INSETS_LANDSCAPE)
                        .build();
        WindowInsetsCompat hubResult =
                mEdgeToEdgeControllerImpl.handleWindowInsets(mView, landscapeInsets);
        assertEquals(Insets.NONE, hubResult.getInsets(WindowInsetsCompat.Type.statusBars()));
        hubPadAdjuster.checkInsets(
                /* expectedTop= */ TOP_INSET_LANDSCAPE,
                /* expectedBottom= */ BOTTOM_INSET_LANDSCAPE);

        // Switching to a customized NTP in Hub defers full top edge-to-edge until Hub finishes
        // hiding.
        clearInvocations(mInsetObserver);
        mTabProvider.set(createCustomNtpTab());
        assertFalse(mEdgeToEdgeControllerImpl.isDrawingToTopEdge());
        assertFalse(mEdgeToEdgeControllerImpl.tabShouldDrawFullTopEdgeToEdge());
        verify(mInsetObserver, never()).retriggerOnApplyWindowInsets();

        clearInvocations(mChangeObserver, mInsetObserver);
        mEdgeToEdgeControllerImpl.onFinishedHiding(LayoutType.HUB);
        verify(mInsetObserver).retriggerOnApplyWindowInsets();
        assertTrue(mEdgeToEdgeControllerImpl.isDrawingToTopEdge());
        assertTrue(mEdgeToEdgeControllerImpl.tabShouldDrawFullTopEdgeToEdge());
        verify(mChangeObserver, atLeastOnce()).onToEdgeChange(anyInt(), anyBoolean(), anyBoolean());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.EDGE_TO_EDGE_TOP_INSET)
    public void testOnBackgroundChanged_fromInitialization() {
        Bitmap bitmap = Bitmap.createBitmap(100, 100, Bitmap.Config.ARGB_8888);
        Matrix portraitMatrix = new Matrix();
        Matrix landscapeMatrix = new Matrix();
        landscapeMatrix.setScale(2f, 9f);
        BackgroundImageInfo imageInfo =
                new BackgroundImageInfo(portraitMatrix, landscapeMatrix, new Point(), new Point());

        NtpCustomizationConfigManager configManager = NtpCustomizationConfigManager.getInstance();
        configManager.setBackgroundTypeForTesting(NtpBackgroundType.IMAGE_FROM_DISK);
        clearInvocations(mInsetObserver);

        configManager.notifyBackgroundImageChanged(
                bitmap,
                imageInfo,
                /* fromInitialization= */ true,
                /* oldType= */ NtpBackgroundType.DEFAULT);
        verify(mInsetObserver, never()).retriggerOnApplyWindowInsets();

        configManager.notifyBackgroundImageChanged(
                bitmap,
                imageInfo,
                /* fromInitialization= */ false,
                /* oldType= */ NtpBackgroundType.DEFAULT);
        verify(mInsetObserver).retriggerOnApplyWindowInsets();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.EDGE_TO_EDGE_TOP_INSET)
    public void testOnBackgroundColorChanged_fromInitialization() {
        NtpBackgroundDataCustomizedColor dataColor =
                new NtpBackgroundDataCustomizedColor(
                        PlatformType.ANDROID,
                        new NtpThemeColorFromHexInfo(mActivity, Color.RED, Color.TRANSPARENT));

        NtpCustomizationConfigManager configManager = NtpCustomizationConfigManager.getInstance();
        configManager.setNtpBackgroundDataForTesting(dataColor);
        configManager.setBackgroundTypeForTesting(NtpBackgroundType.CHROME_COLOR);
        clearInvocations(mInsetObserver);

        configManager.notifyBackgroundColorChanged(
                mActivity, /* fromInitialization= */ true, NtpBackgroundType.DEFAULT);
        assertEquals(dataColor.getNtpThemeColorFromHexInfo(), configManager.getNtpThemeColorInfo());
        verify(mInsetObserver, never()).retriggerOnApplyWindowInsets();

        configManager.notifyBackgroundColorChanged(
                mActivity, /* fromInitialization= */ false, NtpBackgroundType.DEFAULT);
        assertEquals(dataColor.getNtpThemeColorFromHexInfo(), configManager.getNtpThemeColorInfo());
        verify(mInsetObserver).retriggerOnApplyWindowInsets();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.EDGE_TO_EDGE_TOP_INSET)
    public void testOnBackgroundChanged_RefreshWindowInsets() {
        Tab tab =
                createMockTab(
                        JUnitTestGURLs.NTP_URL,
                        /* isNativePage= */ true,
                        /* supportsTopEdgeToEdge= */ false);
        mTabProvider.set(tab);
        clearInvocations(mInsetObserver, mChangeObserver);

        // Verifies that retriggerOnApplyWindowInsets() and ChangeObserver are notified when a
        // customized background is selected.
        when(tab.getNativePage().supportsEdgeToEdgeOnTop()).thenReturn(true);
        mEdgeToEdgeControllerImpl.onNtpBackgroundChanged(
                /* fromInitialization= */ false,
                /* oldType= */ NtpBackgroundType.DEFAULT,
                /* newType= */ NtpBackgroundType.CHROME_COLOR);
        verify(mInsetObserver).retriggerOnApplyWindowInsets();
        verify(mChangeObserver).onToEdgeChange(eq(BOTTOM_INSET), eq(false), eq(false));

        // Verifies that retriggerOnApplyWindowInsets() and ChangeObserver aren't called again when
        // switching between customized backgrounds.
        clearInvocations(mInsetObserver, mChangeObserver);
        mEdgeToEdgeControllerImpl.onNtpBackgroundChanged(
                /* fromInitialization= */ false,
                /* oldType= */ NtpBackgroundType.CHROME_COLOR,
                /* newType= */ NtpBackgroundType.THEME_COLLECTION);
        verify(mInsetObserver, never()).retriggerOnApplyWindowInsets();
        verify(mChangeObserver, never()).onToEdgeChange(anyInt(), anyBoolean(), anyBoolean());

        // Verifies that retriggerOnApplyWindowInsets() and ChangeObserver are notified when
        // customized background is reset.
        when(tab.getNativePage().supportsEdgeToEdgeOnTop()).thenReturn(false);
        mEdgeToEdgeControllerImpl.onNtpBackgroundReset(
                /* oldType= */ NtpBackgroundType.THEME_COLLECTION);
        verify(mInsetObserver).retriggerOnApplyWindowInsets();
        verify(mChangeObserver).onToEdgeChange(eq(BOTTOM_INSET), eq(false), eq(false));

        // Verifies no-op when background type was already default.
        clearInvocations(mInsetObserver, mChangeObserver);
        mEdgeToEdgeControllerImpl.onNtpBackgroundReset(/* oldType= */ NtpBackgroundType.DEFAULT);
        verify(mInsetObserver, never()).retriggerOnApplyWindowInsets();
        verify(mChangeObserver, never()).onToEdgeChange(anyInt(), anyBoolean(), anyBoolean());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.EDGE_TO_EDGE_TOP_INSET)
    public void testTabShouldDrawFullTopEdgeToEdge_NullTab() {
        assertFalse(mEdgeToEdgeControllerImpl.tabShouldDrawFullTopEdgeToEdge());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.EDGE_TO_EDGE_TOP_INSET)
    public void testTabShouldDrawFullTopEdgeToEdge_StandardWebTab() {
        Tab webTab =
                createMockTab(
                        JUnitTestGURLs.HTTP_URL,
                        /* isNativePage= */ false,
                        /* supportsTopEdgeToEdge= */ false);
        mTabProvider.set(webTab);
        assertFalse(mEdgeToEdgeControllerImpl.tabShouldDrawFullTopEdgeToEdge());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.EDGE_TO_EDGE_TOP_INSET)
    public void testTabShouldDrawFullTopEdgeToEdge_DefaultNtpTab() {
        Tab defaultNtpTab =
                createMockTab(
                        JUnitTestGURLs.NTP_URL,
                        /* isNativePage= */ true,
                        /* supportsTopEdgeToEdge= */ false);
        mTabProvider.set(defaultNtpTab);
        assertFalse(mEdgeToEdgeControllerImpl.tabShouldDrawFullTopEdgeToEdge());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.EDGE_TO_EDGE_TOP_INSET)
    public void testTabShouldDrawFullTopEdgeToEdge_CustomNtpTab() {
        Tab customNtpTab =
                createMockTab(
                        JUnitTestGURLs.NTP_URL,
                        /* isNativePage= */ true,
                        /* supportsTopEdgeToEdge= */ true);
        mTabProvider.set(customNtpTab);
        assertTrue(mEdgeToEdgeControllerImpl.tabShouldDrawFullTopEdgeToEdge());
    }

    @Test
    @Config(qualifiers = "xlarge")
    @EnableFeatures(EDGE_TO_EDGE_TOP_INSET_WITH_TOP_E2E)
    public void testTabShouldDrawFullTopEdgeToEdge_UnsupportedConfig() {
        assertFalse(EdgeToEdgeUtils.isEdgelessTopInsetSupported(mActivity));
        Tab customNtpTab =
                createMockTab(
                        JUnitTestGURLs.NTP_URL,
                        /* isNativePage= */ true,
                        /* supportsTopEdgeToEdge= */ true);
        mTabProvider.set(customNtpTab);
        assertFalse(mEdgeToEdgeControllerImpl.isDrawingToTopEdge());
        assertFalse(mEdgeToEdgeControllerImpl.tabShouldDrawFullTopEdgeToEdge());
    }

    @Test
    @EnableFeatures(EDGE_TO_EDGE_TOP_INSET_WITH_TOP_E2E)
    public void testTabShouldDrawFullTopEdgeToEdge_SwitchBetweenCustomNtpAndOptedInWebTab() {
        EdgeToEdgeUtils.setAlwaysDrawWebEdgeToEdgeForTesting(true);
        Tab customNtpTab =
                createMockTab(
                        JUnitTestGURLs.NTP_URL,
                        /* isNativePage= */ true,
                        /* supportsTopEdgeToEdge= */ true);
        mEdgeToEdgeControllerImpl.onTabSwitched(customNtpTab);
        assertTrue(mEdgeToEdgeControllerImpl.isDrawingToTopEdge());
        assertTrue(mEdgeToEdgeControllerImpl.tabShouldDrawFullTopEdgeToEdge());
        clearInvocations(mInsetObserver, mTopInsetObserver, mChangeObserver);

        Tab webTab =
                createMockTab(
                        JUnitTestGURLs.HTTP_URL,
                        /* isNativePage= */ false,
                        /* supportsTopEdgeToEdge= */ true);
        mEdgeToEdgeControllerImpl.onTabSwitched(webTab);
        assertTrue(mEdgeToEdgeControllerImpl.isDrawingToTopEdge());
        assertFalse(mEdgeToEdgeControllerImpl.tabShouldDrawFullTopEdgeToEdge());
        verify(mInsetObserver).retriggerOnApplyWindowInsets();
        verify(mTopInsetObserver, atLeastOnce()).onToEdgeChange(eq(TOP_INSET), eq(true), anyInt());
        verify(mChangeObserver, atLeastOnce())
                .onToEdgeChange(eq(BOTTOM_INSET), anyBoolean(), anyBoolean());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.EDGE_TO_EDGE_TOP_INSET)
    public void testSetStatusIndicatorVisible() {
        Tab tab =
                createMockTab(
                        JUnitTestGURLs.NTP_URL,
                        /* isNativePage= */ true,
                        /* supportsTopEdgeToEdge= */ true);
        mTabProvider.set(tab);

        mEdgeToEdgeControllerImpl.handleWindowInsets(mView, SYSTEM_BARS_WINDOW_INSETS);
        assertTrue(mEdgeToEdgeControllerImpl.isDrawingToTopEdge());
        assertTrue(mEdgeToEdgeControllerImpl.tabShouldDrawFullTopEdgeToEdge());

        // Verify setting the same value (false) is a no-op.
        clearInvocations(mInsetObserver, mChangeObserver);
        mEdgeToEdgeControllerImpl.setStatusIndicatorVisible(false);
        verify(mInsetObserver, never()).retriggerOnApplyWindowInsets();
        verify(mChangeObserver, never()).onToEdgeChange(anyInt(), anyBoolean(), anyBoolean());

        // Set status indicator visible — top inset should NOT be consumed on NTP.
        mEdgeToEdgeControllerImpl.setStatusIndicatorVisible(true);
        verify(mInsetObserver).retriggerOnApplyWindowInsets();
        verify(mChangeObserver).onToEdgeChange(eq(BOTTOM_INSET), eq(false), eq(false));
        mEdgeToEdgeControllerImpl.handleWindowInsets(mView, SYSTEM_BARS_WINDOW_INSETS);
        assertFalse(mEdgeToEdgeControllerImpl.isDrawingToTopEdge());
        assertFalse(mEdgeToEdgeControllerImpl.tabShouldDrawFullTopEdgeToEdge());

        // Hide status indicator — top inset should be consumed again on NTP.
        clearInvocations(mInsetObserver, mChangeObserver);
        mEdgeToEdgeControllerImpl.setStatusIndicatorVisible(false);
        verify(mInsetObserver).retriggerOnApplyWindowInsets();
        verify(mChangeObserver).onToEdgeChange(eq(BOTTOM_INSET), eq(false), eq(false));
        mEdgeToEdgeControllerImpl.handleWindowInsets(mView, SYSTEM_BARS_WINDOW_INSETS);
        assertTrue(mEdgeToEdgeControllerImpl.isDrawingToTopEdge());
        assertTrue(mEdgeToEdgeControllerImpl.tabShouldDrawFullTopEdgeToEdge());
    }

    @Test
    @EnableFeatures(EDGE_TO_EDGE_TOP_INSET_WITH_TOP_E2E)
    public void testSetStatusIndicatorVisible_TopEdgeToEdge_CustomNtp() {
        Tab customNtpTab =
                createMockTab(
                        JUnitTestGURLs.NTP_URL,
                        /* isNativePage= */ true,
                        /* supportsTopEdgeToEdge= */ true);
        when(customNtpTab.getNativePage().supportsEdgeToEdgeOnBottom()).thenReturn(true);
        mTabProvider.set(customNtpTab);
        mEdgeToEdgeControllerImpl.handleWindowInsets(mView, SYSTEM_BARS_WINDOW_INSETS);

        // Verify isDrawingToTopEdge() and tabShouldDrawFullTopEdgeToEdge() update before any
        // ChangeObserver or EdgeToEdgePadAdjuster invocation runs.
        boolean[] expectedFullTopE2e = {true};
        int[] calls = new int[2]; // [observerCalls, adjusterCalls]
        EdgeToEdgeSupplier.ChangeObserver topScalpObserver =
                (bottomInset, isDrawingToEdge, isPageOptedInToEdge) -> {
                    calls[0]++;
                    assertEquals(
                            expectedFullTopE2e[0],
                            mEdgeToEdgeControllerImpl.tabShouldDrawFullTopEdgeToEdge());
                };
        EdgeToEdgePadAdjuster padAdjuster =
                new EdgeToEdgePadAdjuster() {
                    @Override
                    public void overrideBottomInset(int inset) {}

                    @Override
                    public void overrideTopInset(int inset) {
                        calls[1]++;
                        assertEquals(TOP_INSET, inset);
                        assertEquals(
                                expectedFullTopE2e[0],
                                mEdgeToEdgeControllerImpl.isDrawingToTopEdge());
                        assertEquals(
                                expectedFullTopE2e[0],
                                mEdgeToEdgeControllerImpl.tabShouldDrawFullTopEdgeToEdge());
                    }

                    @Override
                    public void destroy() {}
                };
        mEdgeToEdgeControllerImpl.registerObserver(topScalpObserver);
        mEdgeToEdgeControllerImpl.registerAdjuster(padAdjuster);
        assertEquals(1, calls[1]);

        // 1. Show status indicator on custom NTP: both states drop to false before callbacks.
        calls[0] = 0;
        calls[1] = 0;
        expectedFullTopE2e[0] = false;
        mEdgeToEdgeControllerImpl.setStatusIndicatorVisible(true);
        assertFalse(mEdgeToEdgeControllerImpl.isDrawingToTopEdge());
        assertFalse(mEdgeToEdgeControllerImpl.tabShouldDrawFullTopEdgeToEdge());
        assertTrue(calls[0] > 0 && calls[1] > 0);
        verify(mTopInsetObserver, atLeastOnce()).onToEdgeChange(eq(TOP_INSET), eq(false), anyInt());

        // 2. Hide status indicator on custom NTP: both states return to true before callbacks.
        calls[0] = 0;
        calls[1] = 0;
        expectedFullTopE2e[0] = true;
        clearInvocations(mTopInsetObserver);
        mEdgeToEdgeControllerImpl.setStatusIndicatorVisible(false);
        assertTrue(mEdgeToEdgeControllerImpl.isDrawingToTopEdge());
        assertTrue(mEdgeToEdgeControllerImpl.tabShouldDrawFullTopEdgeToEdge());
        assertTrue(calls[0] > 0 && calls[1] > 0);
        verify(mTopInsetObserver, atLeastOnce()).onToEdgeChange(eq(TOP_INSET), eq(true), anyInt());

        // 3. Switch to custom NTP while status indicator is visible: top stays false until hidden.
        expectedFullTopE2e[0] = false;
        mEdgeToEdgeControllerImpl.onTabSwitched(
                createMockTab(
                        JUnitTestGURLs.HTTP_URL,
                        /* isNativePage= */ false,
                        /* supportsTopEdgeToEdge= */ false));
        mEdgeToEdgeControllerImpl.setStatusIndicatorVisible(true);
        calls[0] = 0;
        calls[1] = 0;
        mEdgeToEdgeControllerImpl.onTabSwitched(customNtpTab);
        assertFalse(mEdgeToEdgeControllerImpl.isDrawingToTopEdge());
        assertFalse(mEdgeToEdgeControllerImpl.tabShouldDrawFullTopEdgeToEdge());
        assertTrue(calls[0] > 0 && calls[1] > 0);

        calls[0] = 0;
        calls[1] = 0;
        expectedFullTopE2e[0] = true;
        mEdgeToEdgeControllerImpl.setStatusIndicatorVisible(false);
        assertTrue(mEdgeToEdgeControllerImpl.isDrawingToTopEdge());
        assertTrue(mEdgeToEdgeControllerImpl.tabShouldDrawFullTopEdgeToEdge());
        assertTrue(calls[0] > 0 && calls[1] > 0);

        mEdgeToEdgeControllerImpl.unregisterAdjuster(padAdjuster);
        mEdgeToEdgeControllerImpl.unregisterObserver(topScalpObserver);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.EDGE_TO_EDGE_TOP_INSET)
    public void testTopEdgeChangeOnly_NotifiesEdgeChangeObservers() {
        EdgeToEdgeUtils.setHas3ButtonNavBarForTesting(true);
        mEdgeToEdgeControllerImpl.handleWindowInsets(mView, SYSTEM_BARS_WINDOW_INSETS);
        Tab customNtpTab =
                createMockTab(
                        JUnitTestGURLs.NTP_URL,
                        /* isNativePage= */ true,
                        /* supportsTopEdgeToEdge= */ true);
        clearInvocations(mInsetObserver, mChangeObserver);

        // Switching to a custom NTP on 3-button nav changes top edge-to-edge only.
        mEdgeToEdgeControllerImpl.onTabSwitched(customNtpTab);
        assertTrue(mEdgeToEdgeControllerImpl.isDrawingToTopEdge());
        assertFalse(mEdgeToEdgeControllerImpl.isDrawingToEdge());
        verify(mChangeObserver).onToEdgeChange(eq(BOTTOM_INSET), eq(false), eq(false));

        // Content change on the tab that disables top edge-to-edge notifies ChangeObserver once.
        clearInvocations(mInsetObserver, mChangeObserver);
        when(customNtpTab.getNativePage().supportsEdgeToEdgeOnTop()).thenReturn(false);
        mEdgeToEdgeControllerImpl.getTabObserverForTesting().onContentChanged(customNtpTab);
        assertFalse(mEdgeToEdgeControllerImpl.isDrawingToTopEdge());
        verify(mChangeObserver).onToEdgeChange(eq(BOTTOM_INSET), eq(false), eq(false));
    }

    @Test
    @EnableFeatures(EDGE_TO_EDGE_TOP_INSET_REFACTOR_ONLY)
    public void testTopAndBottomEdgeChange_NotifiesObserversAndUpdatesPaddingOnce() {
        mEdgeToEdgeControllerImpl.handleWindowInsets(mView, SYSTEM_BARS_WINDOW_INSETS);
        assertEquals(
                Insets.of(0, TOP_INSET, 0, BOTTOM_INSET),
                mEdgeToEdgeControllerImpl.getAppliedContentViewPaddingForTesting());
        Tab customNtpTab =
                createMockTab(
                        JUnitTestGURLs.NTP_URL,
                        /* isNativePage= */ true,
                        /* supportsTopEdgeToEdge= */ true);
        when(customNtpTab.getNativePage().supportsEdgeToEdgeOnBottom()).thenReturn(true);
        clearInvocations(mInsetObserver, mChangeObserver);

        // Switching to a custom NTP where both top and bottom edge-to-edge are supported on
        // gesture nav should update padding and notify observers only once.
        mEdgeToEdgeControllerImpl.onTabSwitched(customNtpTab);
        assertTrue(mEdgeToEdgeControllerImpl.isDrawingToTopEdge());
        assertTrue(mEdgeToEdgeControllerImpl.isDrawingToEdge());
        assertEquals(
                Insets.of(0, 0, 0, 0),
                mEdgeToEdgeControllerImpl.getAppliedContentViewPaddingForTesting());
        verify(mChangeObserver, times(1)).onToEdgeChange(eq(BOTTOM_INSET), eq(true), eq(true));
        verify(mInsetObserver, times(1))
                .updateSafeAreaInsetsForEdgeToEdge(eq(Insets.of(0, TOP_INSET, 0, BOTTOM_INSET)));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.EDGE_TO_EDGE_TOP_INSET)
    public void testConstructor_RetriggerOnApplyWindowInsets_WithCustomizedBackground() {
        NtpCustomizationConfigManager configManager = NtpCustomizationConfigManager.getInstance();
        configManager.setBackgroundTypeForTesting(NtpBackgroundType.IMAGE_FROM_DISK);

        Tab tab =
                createMockTab(
                        JUnitTestGURLs.NTP_URL,
                        /* isNativePage= */ true,
                        /* supportsTopEdgeToEdge= */ true);
        mTabProvider.set(tab);

        clearInvocations(mInsetObserver);
        new EdgeToEdgeControllerImpl(
                mActivity,
                mWindowAndroid,
                mTabProvider,
                mOsWrapper,
                mEdgeToEdgeManager,
                mBrowserControlsStateProvider,
                mLayoutManagerSupplier,
                mFullscreenManager,
                /* sideUiStateProviderSupplier= */ null);
        verify(mInsetObserver, atLeastOnce()).retriggerOnApplyWindowInsets();
    }

    Window mockWindowWithRootInsets(WindowInsetsCompat rootInsets) {
        View view =
                new View(mActivity) {
                    @Override
                    public WindowInsets getRootWindowInsets() {
                        return rootInsets.toWindowInsets();
                    }
                };

        Window mockWindow = Mockito.mock(Window.class);
        doReturn(view).when(mockWindow).getDecorView();
        return mockWindow;
    }

    private Tab createMockTab(GURL url, boolean isNativePage, boolean supportsTopEdgeToEdge) {
        Tab tab = Mockito.mock(Tab.class);
        when(tab.getUrl()).thenReturn(url);
        when(tab.isNativePage()).thenReturn(isNativePage);
        when(tab.isIncognito()).thenReturn(false);
        when(tab.getUserDataHost()).thenReturn(new org.chromium.base.UserDataHost());
        when(tab.getWebContents()).thenReturn(mWebContents);
        doNothing().when(tab).addObserver(any());
        if (isNativePage) {
            NativePage nativePage = Mockito.mock(NativePage.class);
            when(nativePage.supportsEdgeToEdgeOnTop()).thenReturn(supportsTopEdgeToEdge);
            when(tab.getNativePage()).thenReturn(nativePage);
        }
        return tab;
    }

    @Test
    @EnableFeatures(ChromeFeatureList.BOTTOM_CONTROLS_JANK_IMPROVEMENT)
    public void testPadAdjusterUpdateDeferredWhileScrolling() {
        final int unused = 0;
        final int browserControlsHeight = BOTTOM_INSET * 2;

        mEdgeToEdgeControllerImpl.setIsOptedIntoBottomEdgeToEdgeForTesting(true);
        mEdgeToEdgeControllerImpl.setIsDrawingToBottomEdgeForTesting(true);
        mEdgeToEdgeControllerImpl.setSystemInsetsForTesting(SYSTEM_INSETS);
        mEdgeToEdgeControllerImpl.setKeyboardInsetsForTesting(null);

        MockPadAdjuster mockPadAdjuster = new MockPadAdjuster();
        mEdgeToEdgeControllerImpl.registerAdjuster(mockPadAdjuster);
        mockPadAdjuster.checkInsets(/* expectedTop= */ 0, /* expectedBottom= */ BOTTOM_INSET);

        // Show browser controls -> inset becomes 0.
        mEdgeToEdgeControllerImpl.onBottomControlsHeightChanged(browserControlsHeight, unused);
        mockPadAdjuster.checkInsets(/* expectedTop= */ 0, /* expectedBottom= */ 0);

        // Start scrolling and hide bottom controls completely.
        mEdgeToEdgeControllerImpl.onContentViewScrollingStateChanged(true);
        mEdgeToEdgeControllerImpl.onControlsOffsetChanged(
                unused,
                unused,
                /* topControlsMinHeightChanged= */ false,
                /* bottomOffset= */ browserControlsHeight,
                unused,
                /* bottomControlsMinHeightChanged= */ false,
                /* requestNewFrame= */ false,
                /* isVisibilityForced= */ false);

        // Pad adjuster update should be deferred while scrolling.
        mockPadAdjuster.checkInsets(/* expectedTop= */ 0, /* expectedBottom= */ 0);

        // When scrolling stops, pad adjusters should be updated to BOTTOM_INSET.
        mEdgeToEdgeControllerImpl.onContentViewScrollingStateChanged(false);
        mockPadAdjuster.checkInsets(/* expectedTop= */ 0, /* expectedBottom= */ BOTTOM_INSET);
    }

    @Test
    public void testConsumeWindowInsets() {
        Insets statusBars = Insets.of(0, TOP_INSET, 0, 0);
        Insets captionBar = Insets.of(0, 40, 0, 0);
        Insets displayCutout = Insets.of(10, 20, 30, 40);
        Insets navBars = Insets.of(0, 0, 0, BOTTOM_INSET);
        Insets tappable = Insets.of(0, 0, 0, BOTTOM_INSET);
        Insets ime = Insets.of(0, 0, 0, BOTTOM_KEYBOARD_INSET);
        Insets mandatoryGestures = Insets.of(5, TOP_INSET, 15, BOTTOM_INSET);

        WindowInsetsCompat inputInsets =
                new WindowInsetsCompat.Builder()
                        .setInsets(WindowInsetsCompat.Type.statusBars(), statusBars)
                        .setInsets(WindowInsetsCompat.Type.captionBar(), captionBar)
                        .setInsets(WindowInsetsCompat.Type.displayCutout(), displayCutout)
                        .setInsets(WindowInsetsCompat.Type.navigationBars(), navBars)
                        .setInsets(WindowInsetsCompat.Type.tappableElement(), tappable)
                        .setInsets(WindowInsetsCompat.Type.ime(), ime)
                        .setInsets(
                                WindowInsetsCompat.Type.mandatorySystemGestures(),
                                mandatoryGestures)
                        .build();

        // 1. Neither top, top display cutout, nor bottom consumed: returns original windowInsets
        // instance.
        WindowInsetsCompat noneConsumed =
                EdgeToEdgeControllerImpl.consumeWindowInsets(inputInsets, ConsumeInset.NONE);
        assertEquals(inputInsets, noneConsumed);
        assertEquals(statusBars, noneConsumed.getInsets(WindowInsetsCompat.Type.statusBars()));
        assertEquals(captionBar, noneConsumed.getInsets(WindowInsetsCompat.Type.captionBar()));
        assertEquals(
                displayCutout, noneConsumed.getInsets(WindowInsetsCompat.Type.displayCutout()));
        assertEquals(navBars, noneConsumed.getInsets(WindowInsetsCompat.Type.navigationBars()));
        assertEquals(tappable, noneConsumed.getInsets(WindowInsetsCompat.Type.tappableElement()));
        assertEquals(ime, noneConsumed.getInsets(WindowInsetsCompat.Type.ime()));
        assertEquals(
                mandatoryGestures,
                noneConsumed.getInsets(WindowInsetsCompat.Type.mandatorySystemGestures()));

        // 2. Top and display cutout consumed: statusBars, captionBar, and top displayCutout
        // are cleared.
        WindowInsetsCompat topConsumed =
                EdgeToEdgeControllerImpl.consumeWindowInsets(
                        inputInsets, ConsumeInset.TOP | ConsumeInset.DISPLAY_CUTOUT);
        assertEquals(Insets.NONE, topConsumed.getInsets(WindowInsetsCompat.Type.statusBars()));
        assertEquals(Insets.NONE, topConsumed.getInsets(WindowInsetsCompat.Type.captionBar()));
        assertEquals(
                Insets.of(10, 0, 30, 40),
                topConsumed.getInsets(WindowInsetsCompat.Type.displayCutout()));
        assertEquals(navBars, topConsumed.getInsets(WindowInsetsCompat.Type.navigationBars()));
        assertEquals(tappable, topConsumed.getInsets(WindowInsetsCompat.Type.tappableElement()));
        assertEquals(ime, topConsumed.getInsets(WindowInsetsCompat.Type.ime()));
        assertEquals(
                mandatoryGestures,
                topConsumed.getInsets(WindowInsetsCompat.Type.mandatorySystemGestures()));

        // 3. Top consumed but display cutout preserved (e.g. persistent fullscreen):
        // statusBars and captionBar are cleared, while displayCutout is untouched.
        WindowInsetsCompat topWithoutCutoutConsumed =
                EdgeToEdgeControllerImpl.consumeWindowInsets(inputInsets, ConsumeInset.TOP);
        assertEquals(
                Insets.NONE,
                topWithoutCutoutConsumed.getInsets(WindowInsetsCompat.Type.statusBars()));
        assertEquals(
                Insets.NONE,
                topWithoutCutoutConsumed.getInsets(WindowInsetsCompat.Type.captionBar()));
        assertEquals(
                displayCutout,
                topWithoutCutoutConsumed.getInsets(WindowInsetsCompat.Type.displayCutout()));
        assertEquals(
                navBars,
                topWithoutCutoutConsumed.getInsets(WindowInsetsCompat.Type.navigationBars()));
        assertEquals(
                tappable,
                topWithoutCutoutConsumed.getInsets(WindowInsetsCompat.Type.tappableElement()));
        assertEquals(ime, topWithoutCutoutConsumed.getInsets(WindowInsetsCompat.Type.ime()));
        assertEquals(
                mandatoryGestures,
                topWithoutCutoutConsumed.getInsets(
                        WindowInsetsCompat.Type.mandatorySystemGestures()));

        // 4. Only bottom consumed: navigationBars, tappableElement, ime, and bottom mandatory
        // system gestures are cleared.
        WindowInsetsCompat bottomConsumed =
                EdgeToEdgeControllerImpl.consumeWindowInsets(inputInsets, ConsumeInset.BOTTOM);
        assertEquals(statusBars, bottomConsumed.getInsets(WindowInsetsCompat.Type.statusBars()));
        assertEquals(captionBar, bottomConsumed.getInsets(WindowInsetsCompat.Type.captionBar()));
        assertEquals(
                displayCutout, bottomConsumed.getInsets(WindowInsetsCompat.Type.displayCutout()));
        assertEquals(
                Insets.NONE, bottomConsumed.getInsets(WindowInsetsCompat.Type.navigationBars()));
        assertEquals(
                Insets.NONE, bottomConsumed.getInsets(WindowInsetsCompat.Type.tappableElement()));
        assertEquals(Insets.NONE, bottomConsumed.getInsets(WindowInsetsCompat.Type.ime()));
        assertEquals(
                Insets.of(5, TOP_INSET, 15, 0),
                bottomConsumed.getInsets(WindowInsetsCompat.Type.mandatorySystemGestures()));

        // 5. Both top and bottom (including display cutout) consumed; bottom displayCutout is
        // preserved.
        WindowInsetsCompat bothConsumed =
                EdgeToEdgeControllerImpl.consumeWindowInsets(
                        inputInsets,
                        ConsumeInset.TOP | ConsumeInset.BOTTOM | ConsumeInset.DISPLAY_CUTOUT);
        assertEquals(Insets.NONE, bothConsumed.getInsets(WindowInsetsCompat.Type.statusBars()));
        assertEquals(Insets.NONE, bothConsumed.getInsets(WindowInsetsCompat.Type.captionBar()));
        assertEquals(
                Insets.of(10, 0, 30, 40),
                bothConsumed.getInsets(WindowInsetsCompat.Type.displayCutout()));
        assertEquals(Insets.NONE, bothConsumed.getInsets(WindowInsetsCompat.Type.navigationBars()));
        assertEquals(
                Insets.NONE, bothConsumed.getInsets(WindowInsetsCompat.Type.tappableElement()));
        assertEquals(Insets.NONE, bothConsumed.getInsets(WindowInsetsCompat.Type.ime()));
        assertEquals(
                Insets.of(5, TOP_INSET, 15, 0),
                bothConsumed.getInsets(WindowInsetsCompat.Type.mandatorySystemGestures()));

        // 6. Left and right (including display cutout) consumed: left and right displayCutout and
        // mandatorySystemGestures are cleared.
        WindowInsetsCompat sidesConsumed =
                EdgeToEdgeControllerImpl.consumeWindowInsets(
                        inputInsets,
                        ConsumeInset.LEFT | ConsumeInset.RIGHT | ConsumeInset.DISPLAY_CUTOUT);
        assertEquals(statusBars, sidesConsumed.getInsets(WindowInsetsCompat.Type.statusBars()));
        assertEquals(captionBar, sidesConsumed.getInsets(WindowInsetsCompat.Type.captionBar()));
        assertEquals(
                Insets.of(0, 20, 0, 40),
                sidesConsumed.getInsets(WindowInsetsCompat.Type.displayCutout()));
        assertEquals(navBars, sidesConsumed.getInsets(WindowInsetsCompat.Type.navigationBars()));
        assertEquals(tappable, sidesConsumed.getInsets(WindowInsetsCompat.Type.tappableElement()));
        assertEquals(ime, sidesConsumed.getInsets(WindowInsetsCompat.Type.ime()));
        assertEquals(
                Insets.of(0, TOP_INSET, 0, BOTTOM_INSET),
                sidesConsumed.getInsets(WindowInsetsCompat.Type.mandatorySystemGestures()));

        // 7. All edges consumed (top, bottom, left, right, and display cutout); bottom
        // displayCutout is still preserved.
        WindowInsetsCompat allConsumed =
                EdgeToEdgeControllerImpl.consumeWindowInsets(
                        inputInsets,
                        ConsumeInset.TOP
                                | ConsumeInset.BOTTOM
                                | ConsumeInset.LEFT
                                | ConsumeInset.RIGHT
                                | ConsumeInset.DISPLAY_CUTOUT);
        assertEquals(Insets.NONE, allConsumed.getInsets(WindowInsetsCompat.Type.statusBars()));
        assertEquals(Insets.NONE, allConsumed.getInsets(WindowInsetsCompat.Type.captionBar()));
        assertEquals(
                Insets.of(0, 0, 0, 40),
                allConsumed.getInsets(WindowInsetsCompat.Type.displayCutout()));
        assertEquals(Insets.NONE, allConsumed.getInsets(WindowInsetsCompat.Type.navigationBars()));
        assertEquals(Insets.NONE, allConsumed.getInsets(WindowInsetsCompat.Type.tappableElement()));
        assertEquals(Insets.NONE, allConsumed.getInsets(WindowInsetsCompat.Type.ime()));
        assertEquals(
                Insets.of(0, TOP_INSET, 0, 0),
                allConsumed.getInsets(WindowInsetsCompat.Type.mandatorySystemGestures()));
    }

    @Test
    @EnableFeatures(EDGE_TO_EDGE_TOP_INSET_WITH_TOP_E2E)
    public void testSideDisplayCutout_ConsumedWhenDrawingToTopEdge() {
        Insets sideDisplayCutout = Insets.of(40, 0, 50, 0);
        WindowInsetsCompat insetsWithSideCutout =
                new WindowInsetsCompat.Builder(SYSTEM_BARS_WINDOW_INSETS)
                        .setInsets(WindowInsetsCompat.Type.displayCutout(), sideDisplayCutout)
                        .build();

        when(mLayoutManager.getActiveLayoutType()).thenReturn(LayoutType.BROWSING);
        when(mTab.isNativePage()).thenReturn(false);
        mTabProvider.set(mTab);

        // 1. Default web page (viewport-fit=auto): isDrawingToTopEdge() is false, so side display
        // cutout insets are preserved.
        assertFalse(mEdgeToEdgeControllerImpl.isDrawingToTopEdge());
        clearInvocations(mInsetObserver);
        WindowInsetsCompat autoResult =
                mEdgeToEdgeControllerImpl.handleWindowInsets(mView, insetsWithSideCutout);
        assertEquals(
                sideDisplayCutout, autoResult.getInsets(WindowInsetsCompat.Type.displayCutout()));
        assertLeftInsetForSafeArea(0);
        assertRightInsetForSafeArea(0);

        // 2. Opted-in web page (viewport-fit=cover): isDrawingToTopEdge() is true, so left and
        // right display cutout insets are consumed and pushed to safe area.
        mEdgeToEdgeControllerImpl.getWebContentsObserver().viewportFitChanged(ViewportFit.COVER);
        assertTrue(mEdgeToEdgeControllerImpl.isDrawingToTopEdge());
        clearInvocations(mInsetObserver);
        WindowInsetsCompat coverResult =
                mEdgeToEdgeControllerImpl.handleWindowInsets(mView, insetsWithSideCutout);
        assertEquals(Insets.NONE, coverResult.getInsets(WindowInsetsCompat.Type.displayCutout()));
        assertLeftInsetForSafeArea(40);
        assertRightInsetForSafeArea(50);

        // 3. Persistent fullscreen: side display cutout insets are preserved for
        // DisplayCutoutController and EdgeToEdgeLayoutCoordinator to handle.
        clearInvocations(mInsetObserver);
        doReturn(true).when(mFullscreenManager).getPersistentFullscreenMode();
        mEdgeToEdgeControllerImpl.onEnterFullscreen(
                mTab, new FullscreenOptions(false, false, INVALID_DISPLAY));
        WindowInsetsCompat fullscreenResult =
                mEdgeToEdgeControllerImpl.handleWindowInsets(mView, insetsWithSideCutout);
        assertEquals(
                sideDisplayCutout,
                fullscreenResult.getInsets(WindowInsetsCompat.Type.displayCutout()));
        assertLeftInsetForSafeArea(0);
        assertRightInsetForSafeArea(0);

        // 4. Exiting fullscreen restores side display cutout consumption and safe area insets.
        clearInvocations(mInsetObserver);
        doReturn(false).when(mFullscreenManager).getPersistentFullscreenMode();
        mEdgeToEdgeControllerImpl.onExitFullscreen(mTab);
        assertLeftInsetForSafeArea(40);
        assertRightInsetForSafeArea(50);

        // 5. Showing the status indicator disables top edge-to-edge, while left and right display
        // cutout insets remain consumed and pushed to safe area.
        mEdgeToEdgeControllerImpl.setStatusIndicatorVisible(true);
        assertFalse(mEdgeToEdgeControllerImpl.isDrawingToTopEdge());
        clearInvocations(mInsetObserver);
        WindowInsetsCompat statusIndicatorResult =
                mEdgeToEdgeControllerImpl.handleWindowInsets(mView, insetsWithSideCutout);
        assertEquals(
                Insets.NONE,
                statusIndicatorResult.getInsets(WindowInsetsCompat.Type.displayCutout()));
        assertTopInsetForSafeArea(0);
        assertLeftInsetForSafeArea(40);
        assertRightInsetForSafeArea(50);
    }

    @Test
    @EnableFeatures(EDGE_TO_EDGE_TOP_INSET_WITH_TOP_E2E)
    public void testSideDisplayCutout_LandscapeRotationUpdatesSafeArea() {
        when(mLayoutManager.getActiveLayoutType()).thenReturn(LayoutType.BROWSING);
        when(mTab.isNativePage()).thenReturn(false);
        mTabProvider.set(mTab);
        mEdgeToEdgeControllerImpl.getWebContentsObserver().viewportFitChanged(ViewportFit.COVER);

        // Landscape 90°: cutout on the left.
        WindowInsetsCompat leftCutoutInsets =
                new WindowInsetsCompat.Builder(SYSTEM_BARS_WINDOW_INSETS)
                        .setInsets(WindowInsetsCompat.Type.displayCutout(), Insets.of(40, 0, 0, 0))
                        .build();
        clearInvocations(mInsetObserver);
        mEdgeToEdgeControllerImpl.handleWindowInsets(mView, leftCutoutInsets);
        assertLeftInsetForSafeArea(40);
        assertRightInsetForSafeArea(0);

        // Rotate 90° -> 270°: systemBars remain unchanged, cutout moves to the right.
        WindowInsetsCompat rightCutoutInsets =
                new WindowInsetsCompat.Builder(SYSTEM_BARS_WINDOW_INSETS)
                        .setInsets(WindowInsetsCompat.Type.displayCutout(), Insets.of(0, 0, 50, 0))
                        .build();
        clearInvocations(mInsetObserver);
        mEdgeToEdgeControllerImpl.handleWindowInsets(mView, rightCutoutInsets);
        assertLeftInsetForSafeArea(0);
        assertRightInsetForSafeArea(50);
    }

    @Test
    @EnableFeatures(EDGE_TO_EDGE_TOP_INSET_WITH_TOP_E2E)
    public void testSideDisplayCutout_PreservedInHubLayout() {
        Insets sideDisplayCutout = Insets.of(40, 0, 50, 0);
        WindowInsetsCompat insetsWithSideCutout =
                new WindowInsetsCompat.Builder(SYSTEM_BARS_WINDOW_INSETS)
                        .setInsets(WindowInsetsCompat.Type.displayCutout(), sideDisplayCutout)
                        .build();
        doAnswer(
                        (inv) -> {
                            mWindowInsetsListenerCaptor
                                    .getValue()
                                    .onApplyWindowInsets(mView, insetsWithSideCutout);
                            return null;
                        })
                .when(mInsetObserver)
                .retriggerOnApplyWindowInsets();

        when(mLayoutManager.getActiveLayoutType()).thenReturn(LayoutType.BROWSING);
        when(mTab.isNativePage()).thenReturn(false);
        mTabProvider.set(mTab);

        // On a non-opted-in page, entering HUB does not flip side cutout consumption.
        clearInvocations(mInsetObserver);
        when(mLayoutManager.getActiveLayoutType()).thenReturn(LayoutType.HUB);
        mEdgeToEdgeControllerImpl.onStartedShowing(LayoutType.HUB);
        verify(mInsetObserver, never()).retriggerOnApplyWindowInsets();
        when(mLayoutManager.getActiveLayoutType()).thenReturn(LayoutType.BROWSING);
        mEdgeToEdgeControllerImpl.onStartedShowing(LayoutType.BROWSING);

        clearInvocations(mInsetObserver);
        mEdgeToEdgeControllerImpl.getWebContentsObserver().viewportFitChanged(ViewportFit.COVER);
        WindowInsetsCompat browsingResult =
                mEdgeToEdgeControllerImpl.handleWindowInsets(mView, insetsWithSideCutout);
        assertEquals(
                Insets.NONE, browsingResult.getInsets(WindowInsetsCompat.Type.displayCutout()));
        assertLeftInsetForSafeArea(40);
        assertRightInsetForSafeArea(50);

        // Entering Hub keeps side display cutout insets unconsumed for pillarboxing and clears
        // left/right safe area insets.
        clearInvocations(mInsetObserver);
        when(mLayoutManager.getActiveLayoutType()).thenReturn(LayoutType.HUB);
        mEdgeToEdgeControllerImpl.onStartedShowing(LayoutType.HUB);
        mEdgeToEdgeControllerImpl.onFinishedShowing(LayoutType.HUB);
        verify(mInsetObserver).retriggerOnApplyWindowInsets();
        WindowInsetsCompat hubResult =
                mEdgeToEdgeControllerImpl.handleWindowInsets(mView, insetsWithSideCutout);
        assertEquals(
                sideDisplayCutout, hubResult.getInsets(WindowInsetsCompat.Type.displayCutout()));
        assertLeftInsetForSafeArea(0);
        assertRightInsetForSafeArea(0);

        // Returning to BROWSING restores side display cutout consumption and safe area insets.
        // Match LayoutManagerImpl#doneHiding(), which fires onFinishedHiding(HUB) before switching
        // getActiveLayoutType() to BROWSING and firing onStartedShowing(BROWSING).
        mEdgeToEdgeControllerImpl.onFinishedHiding(LayoutType.HUB);
        clearInvocations(mInsetObserver);
        when(mLayoutManager.getActiveLayoutType()).thenReturn(LayoutType.BROWSING);
        mEdgeToEdgeControllerImpl.onStartedShowing(LayoutType.BROWSING);
        mEdgeToEdgeControllerImpl.onFinishedShowing(LayoutType.BROWSING);
        verify(mInsetObserver).retriggerOnApplyWindowInsets();
        WindowInsetsCompat returnedResult =
                mEdgeToEdgeControllerImpl.handleWindowInsets(mView, insetsWithSideCutout);
        assertEquals(
                Insets.NONE, returnedResult.getInsets(WindowInsetsCompat.Type.displayCutout()));
        assertLeftInsetForSafeArea(40);
        assertRightInsetForSafeArea(50);
    }

    @Test
    @EnableFeatures(EDGE_TO_EDGE_TOP_INSET_WITH_TOP_E2E)
    public void testSideDisplayCutout_PreservedOnCustomNtp() {
        Insets sideDisplayCutout = Insets.of(40, 0, 50, 0);
        WindowInsetsCompat insetsWithSideCutout =
                new WindowInsetsCompat.Builder(SYSTEM_BARS_WINDOW_INSETS)
                        .setInsets(WindowInsetsCompat.Type.displayCutout(), sideDisplayCutout)
                        .build();

        when(mLayoutManager.getActiveLayoutType()).thenReturn(LayoutType.BROWSING);
        Tab customNtpTab =
                createMockTab(
                        JUnitTestGURLs.NTP_URL,
                        /* isNativePage= */ true,
                        /* supportsTopEdgeToEdge= */ true);
        mTabProvider.set(customNtpTab);
        assertTrue(mEdgeToEdgeControllerImpl.isDrawingToTopEdge());
        assertTrue(mEdgeToEdgeControllerImpl.tabShouldDrawFullTopEdgeToEdge());

        clearInvocations(mInsetObserver);
        WindowInsetsCompat result =
                mEdgeToEdgeControllerImpl.handleWindowInsets(mView, insetsWithSideCutout);
        assertEquals(sideDisplayCutout, result.getInsets(WindowInsetsCompat.Type.displayCutout()));
        assertLeftInsetForSafeArea(0);
        assertRightInsetForSafeArea(0);
    }

    @Test
    @EnableFeatures(EDGE_TO_EDGE_TOP_INSET_WITH_TOP_E2E)
    public void testSideDisplayCutout_PreservedWhileSideUiReservesWidth() {
        recreateControllerWithSideUiProvider(SIDE_UI_WIDTH);

        assertTrue(mEdgeToEdgeControllerImpl.isDrawingToTopEdge());
        assertLeftInsetForSafeArea(0);
        assertRightInsetForSafeArea(0);
        assertSideDisplayCutoutConsumed(false);

        // The posted onAvailable() callback does not add the observer a second time.
        ShadowLooper.idleMainLooper();
        verify(mSideUiStateProvider).addObserver(any());
    }

    @Test
    @EnableFeatures(EDGE_TO_EDGE_TOP_INSET_WITH_TOP_E2E)
    public void testSideDisplayCutout_SideUiOpen_StopsConsumingOnStarted() {
        SideUiObserver sideUiObserver = recreateControllerWithSideUiProvider(/* sideUiWidth= */ 0);
        assertSideDisplayCutoutConsumed(true);

        // The pillarbox comes back before the SideUI slides in.
        UiUpdateRequest request = UiUpdateRequest.getRequestForTesting(false);
        clearInvocations(mInsetObserver);
        sideUiObserver.onSideUiSpecsChangeStarted(createSideUiSpecs(SIDE_UI_WIDTH), request);
        verify(mInsetObserver, times(1)).retriggerOnApplyWindowInsets();
        assertLeftInsetForSafeArea(0);
        assertRightInsetForSafeArea(0);
        assertSideDisplayCutoutConsumed(false);

        // Completing the change does not retrigger again.
        clearInvocations(mInsetObserver);
        sideUiObserver.onSideUiSpecsChangeCompleted(createSideUiSpecs(SIDE_UI_WIDTH), request);
        verify(mInsetObserver, never()).retriggerOnApplyWindowInsets();
        assertSideDisplayCutoutConsumed(false);
    }

    @Test
    @EnableFeatures(EDGE_TO_EDGE_TOP_INSET_WITH_TOP_E2E)
    public void testSideDisplayCutout_SideUiClose_ResumesOnCompleted() {
        SideUiObserver sideUiObserver = recreateControllerWithSideUiProvider(SIDE_UI_WIDTH);
        assertSideDisplayCutoutConsumed(false);

        // The closing SideUI is still on screen, so the pillarbox stays.
        UiUpdateRequest request = UiUpdateRequest.getRequestForTesting(false);
        clearInvocations(mInsetObserver);
        sideUiObserver.onSideUiSpecsChangeStarted(createSideUiSpecs(/* rightWidth= */ 0), request);
        verify(mInsetObserver, never()).retriggerOnApplyWindowInsets();
        verify(mInsetObserver, never()).updateSafeAreaInsetsForEdgeToEdge(any());
        assertSideDisplayCutoutConsumed(false);

        // The pillarbox goes away after the SideUI is gone.
        clearInvocations(mInsetObserver);
        sideUiObserver.onSideUiSpecsChangeCompleted(
                createSideUiSpecs(/* rightWidth= */ 0), request);
        verify(mInsetObserver, times(1)).retriggerOnApplyWindowInsets();
        assertLeftInsetForSafeArea(SIDE_DISPLAY_CUTOUT.left);
        assertRightInsetForSafeArea(SIDE_DISPLAY_CUTOUT.right);
        assertSideDisplayCutoutConsumed(true);
    }

    @Test
    @EnableFeatures(EDGE_TO_EDGE_TOP_INSET_WITH_TOP_E2E)
    public void testSideDisplayCutout_PreservedWhileLeftSideUiReservesWidth() {
        // Today only Vertical Tabs anchors left, and it is tablet-only. This test guards the
        // any-side contract.
        recreateControllerWithSideUiProvider(/* leftWidth= */ SIDE_UI_WIDTH, /* rightWidth= */ 0);

        assertLeftInsetForSafeArea(0);
        assertRightInsetForSafeArea(0);
        assertSideDisplayCutoutConsumed(false);
    }

    @Test
    @EnableFeatures(EDGE_TO_EDGE_TOP_INSET_WITH_TOP_E2E)
    public void testSideDisplayCutout_SideUiClose_PreservedWhileOtherSideReservesWidth() {
        SideUiObserver sideUiObserver =
                recreateControllerWithSideUiProvider(
                        /* leftWidth= */ SIDE_UI_WIDTH, /* rightWidth= */ SIDE_UI_WIDTH);
        assertSideDisplayCutoutConsumed(false);

        // The right SideUI closes, but the left SideUI still reserves width.
        UiUpdateRequest request = UiUpdateRequest.getRequestForTesting(false);
        SideUiSpecs leftOnlySpecs =
                createSideUiSpecs(/* leftWidth= */ SIDE_UI_WIDTH, /* rightWidth= */ 0);
        clearInvocations(mInsetObserver);
        sideUiObserver.onSideUiSpecsChangeStarted(leftOnlySpecs, request);
        sideUiObserver.onSideUiSpecsChangeCompleted(leftOnlySpecs, request);
        verify(mInsetObserver, never()).retriggerOnApplyWindowInsets();
        verify(mInsetObserver, never()).updateSafeAreaInsetsForEdgeToEdge(any());
        assertSideDisplayCutoutConsumed(false);

        // The pillarbox goes away after both SideUIs are gone.
        SideUiSpecs noSideUiSpecs = createSideUiSpecs(/* leftWidth= */ 0, /* rightWidth= */ 0);
        clearInvocations(mInsetObserver);
        sideUiObserver.onSideUiSpecsChangeStarted(noSideUiSpecs, request);
        sideUiObserver.onSideUiSpecsChangeCompleted(noSideUiSpecs, request);
        verify(mInsetObserver, times(1)).retriggerOnApplyWindowInsets();
        assertLeftInsetForSafeArea(SIDE_DISPLAY_CUTOUT.left);
        assertRightInsetForSafeArea(SIDE_DISPLAY_CUTOUT.right);
        assertSideDisplayCutoutConsumed(true);
    }

    @Test
    @EnableFeatures(EDGE_TO_EDGE_TOP_INSET_WITH_TOP_E2E)
    public void testSideDisplayCutout_SideUiResize_NoRetriggerWhenUnchanged() {
        SideUiObserver sideUiObserver = recreateControllerWithSideUiProvider(SIDE_UI_WIDTH);

        UiUpdateRequest liveRequest =
                UiUpdateRequest.getRequestForTesting(false, UpdateReason.RESIZE_LIVE);
        UiUpdateRequest committedRequest =
                UiUpdateRequest.getRequestForTesting(false, UpdateReason.RESIZE_COMMITTED);
        SideUiSpecs liveSpecs = createSideUiSpecs(SIDE_UI_WIDTH + 50);
        SideUiSpecs committedSpecs = createSideUiSpecs(SIDE_UI_WIDTH + 100);
        clearInvocations(mInsetObserver);
        sideUiObserver.onSideUiSpecsChangeStarted(liveSpecs, liveRequest);
        sideUiObserver.onSideUiSpecsChangeCompleted(liveSpecs, liveRequest);
        sideUiObserver.onSideUiSpecsChangeStarted(committedSpecs, committedRequest);
        sideUiObserver.onSideUiSpecsChangeCompleted(committedSpecs, committedRequest);
        verify(mInsetObserver, never()).retriggerOnApplyWindowInsets();
        verify(mInsetObserver, never()).updateSafeAreaInsetsForEdgeToEdge(any());
        assertSideDisplayCutoutConsumed(false);
    }

    @Test
    @EnableFeatures(EDGE_TO_EDGE_TOP_INSET_WITH_TOP_E2E)
    public void testSideDisplayCutout_SideUiProviderArrivesLate() {
        OneshotSupplierImpl<SideUiStateProvider> sideUiStateProviderSupplier =
                new OneshotSupplierImpl<>();
        recreateControllerForSideUi(sideUiStateProviderSupplier);
        assertSideDisplayCutoutConsumed(true);

        when(mSideUiStateProvider.getCurrentSideUiSpecs())
                .thenReturn(createSideUiSpecs(SIDE_UI_WIDTH));
        clearInvocations(mInsetObserver);
        sideUiStateProviderSupplier.set(mSideUiStateProvider);
        ShadowLooper.idleMainLooper();

        verify(mSideUiStateProvider).addObserver(any());
        verify(mInsetObserver, times(1)).retriggerOnApplyWindowInsets();
        assertLeftInsetForSafeArea(0);
        assertRightInsetForSafeArea(0);
        assertSideDisplayCutoutConsumed(false);
    }

    @Test
    @EnableFeatures(EDGE_TO_EDGE_TOP_INSET_WITH_TOP_E2E)
    public void testSideDisplayCutout_NullSideUiSupplier() {
        recreateControllerForSideUi(/* sideUiStateProviderSupplier= */ null);

        assertLeftInsetForSafeArea(SIDE_DISPLAY_CUTOUT.left);
        assertRightInsetForSafeArea(SIDE_DISPLAY_CUTOUT.right);
        assertSideDisplayCutoutConsumed(true);
    }

    @Test
    @EnableFeatures(EDGE_TO_EDGE_TOP_INSET_WITH_TOP_E2E)
    public void testDestroy_RemovesSideUiObserver() {
        SideUiObserver sideUiObserver = recreateControllerWithSideUiProvider(/* sideUiWidth= */ 0);

        mEdgeToEdgeControllerImpl.destroy();
        mEdgeToEdgeControllerImpl = null;
        verify(mSideUiStateProvider).removeObserver(sideUiObserver);
    }

    @Test
    @EnableFeatures(EDGE_TO_EDGE_TOP_INSET_WITH_TOP_E2E)
    public void testDestroy_IgnoresLateSideUiProvider() {
        OneshotSupplierImpl<SideUiStateProvider> sideUiStateProviderSupplier =
                new OneshotSupplierImpl<>();
        recreateControllerForSideUi(sideUiStateProviderSupplier);

        mEdgeToEdgeControllerImpl.destroy();
        mEdgeToEdgeControllerImpl = null;
        sideUiStateProviderSupplier.set(mSideUiStateProvider);
        ShadowLooper.idleMainLooper();
        verify(mSideUiStateProvider, never()).addObserver(any());
    }

    /** Returns specs with no SideUI on the left and a SideUI of {@code rightWidth} on the right. */
    private static SideUiSpecs createSideUiSpecs(int rightWidth) {
        return createSideUiSpecs(/* leftWidth= */ 0, rightWidth);
    }

    /**
     * Returns specs with a left SideUI of {@code leftWidth} and a right SideUI of {@code
     * rightWidth}. A width of 0 means that no SideUI shows on that side.
     */
    private static SideUiSpecs createSideUiSpecs(int leftWidth, int rightWidth) {
        return new SideUiSpecs(
                Map.of(
                        AnchorSide.LEFT,
                        createSideUiSize(leftWidth),
                        AnchorSide.RIGHT,
                        createSideUiSize(rightWidth)));
    }

    private static SideUiSize createSideUiSize(int width) {
        return new SideUiSize(width, width > 0 ? HeightType.TOOLBAR : HeightType.NOT_APPLICABLE);
    }

    private static WindowInsetsCompat createInsetsWithSideDisplayCutout() {
        return new WindowInsetsCompat.Builder(SYSTEM_BARS_WINDOW_INSETS)
                .setInsets(WindowInsetsCompat.Type.displayCutout(), SIDE_DISPLAY_CUTOUT)
                .build();
    }

    /**
     * Recreates the controller with {@code sideUiStateProviderSupplier}. The window has {@link
     * #SIDE_DISPLAY_CUTOUT}, and the current tab is a web page with viewport-fit=cover.
     */
    private void recreateControllerForSideUi(
            @Nullable OneshotSupplier<SideUiStateProvider> sideUiStateProviderSupplier) {
        WindowInsetsCompat insetsWithSideCutout = createInsetsWithSideDisplayCutout();
        doAnswer(
                        (inv) -> {
                            mWindowInsetsListenerCaptor
                                    .getValue()
                                    .onApplyWindowInsets(mView, insetsWithSideCutout);
                            return null;
                        })
                .when(mInsetObserver)
                .retriggerOnApplyWindowInsets();
        when(mLayoutManager.getActiveLayoutType()).thenReturn(LayoutType.BROWSING);
        when(mTab.isNativePage()).thenReturn(false);

        mEdgeToEdgeControllerImpl.destroy();
        mEdgeToEdgeControllerImpl =
                new EdgeToEdgeControllerImpl(
                        mActivity,
                        mWindowAndroid,
                        mTabProvider,
                        mOsWrapper,
                        mEdgeToEdgeManager,
                        mBrowserControlsStateProvider,
                        mLayoutManagerSupplier,
                        mFullscreenManager,
                        sideUiStateProviderSupplier);
        mTabProvider.set(mTab);
        mEdgeToEdgeControllerImpl.getWebContentsObserver().viewportFitChanged(ViewportFit.COVER);
    }

    /**
     * Recreates the controller with a {@link SideUiStateProvider} that is available at creation and
     * has a SideUI of {@code sideUiWidth} on the right. Returns the observer that the controller
     * added.
     */
    private SideUiObserver recreateControllerWithSideUiProvider(int sideUiWidth) {
        return recreateControllerWithSideUiProvider(/* leftWidth= */ 0, sideUiWidth);
    }

    /**
     * Recreates the controller with a {@link SideUiStateProvider} that is available at creation and
     * has a left SideUI of {@code leftWidth} and a right SideUI of {@code rightWidth}. Returns the
     * observer that the controller added.
     */
    private SideUiObserver recreateControllerWithSideUiProvider(int leftWidth, int rightWidth) {
        when(mSideUiStateProvider.getCurrentSideUiSpecs())
                .thenReturn(createSideUiSpecs(leftWidth, rightWidth));
        OneshotSupplierImpl<SideUiStateProvider> sideUiStateProviderSupplier =
                new OneshotSupplierImpl<>();
        sideUiStateProviderSupplier.set(mSideUiStateProvider);
        recreateControllerForSideUi(sideUiStateProviderSupplier);
        verify(mSideUiStateProvider).addObserver(mSideUiObserverCaptor.capture());
        return mSideUiObserverCaptor.getValue();
    }

    /** Checks whether the controller consumes the left and right display cutout. */
    private void assertSideDisplayCutoutConsumed(boolean consumed) {
        WindowInsetsCompat result =
                mEdgeToEdgeControllerImpl.handleWindowInsets(
                        mView, createInsetsWithSideDisplayCutout());
        assertEquals(
                consumed ? Insets.NONE : SIDE_DISPLAY_CUTOUT,
                result.getInsets(WindowInsetsCompat.Type.displayCutout()));
    }

    @Test
    @EnableFeatures(EDGE_TO_EDGE_TOP_INSET_WITH_TOP_E2E)
    public void testBottomDisplayCutout_PreservedOnAutoPageWithTopScalpAndBottomChin() {
        Insets bottomCutout = Insets.of(0, 0, 0, BOTTOM_INSET + 30);
        WindowInsetsCompat insetsWithBottomCutout =
                new WindowInsetsCompat.Builder(SYSTEM_BARS_WINDOW_INSETS)
                        .setInsets(WindowInsetsCompat.Type.displayCutout(), bottomCutout)
                        .build();

        when(mLayoutManager.getActiveLayoutType()).thenReturn(LayoutType.BROWSING);
        when(mTab.isNativePage()).thenReturn(false);
        mTabProvider.set(mTab);
        assertFalse(mEdgeToEdgeControllerImpl.isDrawingToTopEdge());

        clearInvocations(mInsetObserver);
        WindowInsetsCompat result =
                mEdgeToEdgeControllerImpl.handleWindowInsets(mView, insetsWithBottomCutout);
        assertEquals(Insets.NONE, result.getInsets(WindowInsetsCompat.Type.statusBars()));
        assertEquals(Insets.NONE, result.getInsets(WindowInsetsCompat.Type.navigationBars()));
        assertEquals(bottomCutout, result.getInsets(WindowInsetsCompat.Type.displayCutout()));
        assertBottomInsetForSafeArea(BOTTOM_INSET);
    }

    @Test
    @EnableFeatures(EDGE_TO_EDGE_TOP_INSET_REFACTOR_ONLY)
    public void testBottomDisplayCutout_PreservedOnCustomNtpRefactorOnly() {
        Insets cutout = Insets.of(0, TOP_INSET + 20, 0, BOTTOM_INSET + 30);
        WindowInsetsCompat insetsWithCutout =
                new WindowInsetsCompat.Builder(SYSTEM_BARS_WINDOW_INSETS)
                        .setInsets(WindowInsetsCompat.Type.displayCutout(), cutout)
                        .build();

        when(mLayoutManager.getActiveLayoutType()).thenReturn(LayoutType.BROWSING);
        Tab customNtpTab =
                createMockTab(
                        JUnitTestGURLs.NTP_URL,
                        /* isNativePage= */ true,
                        /* supportsTopEdgeToEdge= */ true);
        when(customNtpTab.getNativePage().supportsEdgeToEdgeOnBottom()).thenReturn(true);
        mTabProvider.set(customNtpTab);
        assertTrue(mEdgeToEdgeControllerImpl.isDrawingToTopEdge());

        clearInvocations(mInsetObserver);
        WindowInsetsCompat result =
                mEdgeToEdgeControllerImpl.handleWindowInsets(mView, insetsWithCutout);
        assertEquals(
                Insets.of(0, 0, 0, BOTTOM_INSET + 30),
                result.getInsets(WindowInsetsCompat.Type.displayCutout()));
        assertTopInsetForSafeArea(TOP_INSET + 20);
        assertBottomInsetForSafeArea(BOTTOM_INSET);
    }

    @Test
    @EnableFeatures(EDGE_TO_EDGE_TOP_INSET_WITH_TOP_E2E)
    public void testSideInsets_LandscapeThreeButtonNav_PreservesSideNavBar() {
        EdgeToEdgeUtils.setHas3ButtonNavBarForTesting(true);

        Insets leftCutout = Insets.of(40, 0, 0, 0);
        Insets rightNavBar = Insets.of(0, 0, BOTTOM_INSET, 0);
        WindowInsetsCompat landscapeThreeButtonInsets =
                new WindowInsetsCompat.Builder()
                        .setInsets(
                                WindowInsetsCompat.Type.statusBars(),
                                Insets.of(0, TOP_INSET_LANDSCAPE, 0, 0))
                        .setInsets(WindowInsetsCompat.Type.navigationBars(), rightNavBar)
                        .setInsets(WindowInsetsCompat.Type.tappableElement(), rightNavBar)
                        .setInsets(WindowInsetsCompat.Type.displayCutout(), leftCutout)
                        .build();

        when(mLayoutManager.getActiveLayoutType()).thenReturn(LayoutType.BROWSING);
        when(mTab.isNativePage()).thenReturn(false);
        mTabProvider.set(mTab);
        mEdgeToEdgeControllerImpl.getWebContentsObserver().viewportFitChanged(ViewportFit.COVER);
        assertTrue(mEdgeToEdgeControllerImpl.isDrawingToTopEdge());

        clearInvocations(mInsetObserver);
        WindowInsetsCompat result =
                mEdgeToEdgeControllerImpl.handleWindowInsets(mView, landscapeThreeButtonInsets);
        // The right 3-button navigation bar must not be consumed, while the left display cutout is
        // consumed and pushed to safe area.
        assertEquals(rightNavBar, result.getInsets(WindowInsetsCompat.Type.navigationBars()));
        assertEquals(rightNavBar, result.getInsets(WindowInsetsCompat.Type.tappableElement()));
        assertEquals(Insets.NONE, result.getInsets(WindowInsetsCompat.Type.displayCutout()));
        assertEquals(
                BOTTOM_INSET,
                mEdgeToEdgeControllerImpl.getAppliedContentViewPaddingForTesting().right);
        assertLeftInsetForSafeArea(40);
        assertRightInsetForSafeArea(0);
    }

    @Test
    @DisableFeatures(ChromeFeatureList.EDGE_TO_EDGE_TOP_INSET)
    public void testFullscreen_TopInsetDisabled_PreservesDisplayCutout() {
        Insets displayCutout = Insets.of(0, TOP_INSET, 0, 0);
        WindowInsetsCompat insetsWithCutout =
                new WindowInsetsCompat.Builder(SYSTEM_BARS_WINDOW_INSETS)
                        .setInsets(WindowInsetsCompat.Type.displayCutout(), displayCutout)
                        .build();

        doReturn(true).when(mFullscreenManager).getPersistentFullscreenMode();
        mEdgeToEdgeControllerImpl.onEnterFullscreen(
                mTab, new FullscreenOptions(false, false, INVALID_DISPLAY));

        WindowInsetsCompat result =
                mEdgeToEdgeControllerImpl.handleWindowInsets(mView, insetsWithCutout);
        assertEquals(Insets.NONE, result.getInsets(WindowInsetsCompat.Type.statusBars()));
        assertEquals(Insets.NONE, result.getInsets(WindowInsetsCompat.Type.captionBar()));
        assertEquals(Insets.NONE, result.getInsets(WindowInsetsCompat.Type.navigationBars()));
        assertEquals(displayCutout, result.getInsets(WindowInsetsCompat.Type.displayCutout()));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.EDGE_TO_EDGE_TOP_INSET)
    public void testFullscreen_TopInsetEnabled_PreservesDisplayCutoutInFullscreen() {
        ChromeFeatureList.sEdgeToEdgeTopInsetEnableTopEdgeToEdge.setForTesting(true);
        Insets displayCutout = Insets.of(0, TOP_INSET, 0, 0);
        WindowInsetsCompat insetsWithCutout =
                new WindowInsetsCompat.Builder(SYSTEM_BARS_WINDOW_INSETS)
                        .setInsets(WindowInsetsCompat.Type.displayCutout(), displayCutout)
                        .build();

        doReturn(true).when(mFullscreenManager).getPersistentFullscreenMode();
        mEdgeToEdgeControllerImpl.onEnterFullscreen(
                mTab, new FullscreenOptions(false, false, INVALID_DISPLAY));

        WindowInsetsCompat fullscreenResult =
                mEdgeToEdgeControllerImpl.handleWindowInsets(mView, insetsWithCutout);
        assertEquals(Insets.NONE, fullscreenResult.getInsets(WindowInsetsCompat.Type.statusBars()));
        assertEquals(Insets.NONE, fullscreenResult.getInsets(WindowInsetsCompat.Type.captionBar()));
        assertEquals(
                displayCutout, fullscreenResult.getInsets(WindowInsetsCompat.Type.displayCutout()));

        doReturn(false).when(mFullscreenManager).getPersistentFullscreenMode();
        mEdgeToEdgeControllerImpl.onExitFullscreen(mTab);

        WindowInsetsCompat nonFullscreenResult =
                mEdgeToEdgeControllerImpl.handleWindowInsets(mView, insetsWithCutout);
        assertEquals(
                Insets.NONE, nonFullscreenResult.getInsets(WindowInsetsCompat.Type.statusBars()));
        assertEquals(
                Insets.NONE, nonFullscreenResult.getInsets(WindowInsetsCompat.Type.captionBar()));
        assertEquals(
                Insets.NONE,
                nonFullscreenResult.getInsets(WindowInsetsCompat.Type.displayCutout()));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.EDGE_TO_EDGE_TOP_INSET)
    public void padAdjusters_topInsetEnabled_padsTopInset() {
        ChromeFeatureList.sEdgeToEdgeTopInsetEnableTopEdgeToEdge.setForTesting(true);
        mEdgeToEdgeControllerImpl.setSystemInsetsForTesting(SYSTEM_INSETS);

        MockPadAdjuster mockPadAdjuster = new MockPadAdjuster();
        mEdgeToEdgeControllerImpl.registerAdjuster(mockPadAdjuster);
        mockPadAdjuster.checkInsets(/* expectedTop= */ TOP_INSET, /* expectedBottom= */ 0);

        mEdgeToEdgeControllerImpl.handleWindowInsets(mView, SYSTEM_BARS_WINDOW_INSETS);
        mockPadAdjuster.checkInsets(/* expectedTop= */ TOP_INSET, /* expectedBottom= */ 0);
    }

    @Test
    @DisableFeatures(ChromeFeatureList.EDGE_TO_EDGE_TOP_INSET)
    public void padAdjusters_topInsetDisabled_noTopInset() {
        mEdgeToEdgeControllerImpl.setSystemInsetsForTesting(SYSTEM_INSETS);

        MockPadAdjuster mockPadAdjuster = new MockPadAdjuster();
        mEdgeToEdgeControllerImpl.registerAdjuster(mockPadAdjuster);
        mockPadAdjuster.checkInsets(/* expectedTop= */ 0, /* expectedBottom= */ 0);

        mEdgeToEdgeControllerImpl.handleWindowInsets(mView, SYSTEM_BARS_WINDOW_INSETS);
        mockPadAdjuster.checkInsets(/* expectedTop= */ 0, /* expectedBottom= */ 0);
    }

    @Test
    @Config(qualifiers = "sw600dp")
    @EnableFeatures(ChromeFeatureList.EDGE_TO_EDGE_TOP_INSET)
    public void padAdjusters_topInsetTablet_noTopInset() {
        ChromeFeatureList.sEdgeToEdgeTopInsetEnableTopEdgeToEdge.setForTesting(true);
        mEdgeToEdgeControllerImpl.setSystemInsetsForTesting(SYSTEM_INSETS);

        MockPadAdjuster mockPadAdjuster = new MockPadAdjuster();
        mEdgeToEdgeControllerImpl.registerAdjuster(mockPadAdjuster);
        mockPadAdjuster.checkInsets(/* expectedTop= */ 0, /* expectedBottom= */ 0);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.EDGE_TO_EDGE_TOP_INSET)
    public void testTopInset_PadAdjusterNotified() {
        ChromeFeatureList.sEdgeToEdgeTopInsetEnableTopEdgeToEdge.setForTesting(false);
        Tab ntpTab =
                createMockTab(
                        JUnitTestGURLs.NTP_URL,
                        /* isNativePage= */ true,
                        /* supportsTopEdgeToEdge= */ true);
        mEdgeToEdgeControllerImpl.onTabSwitched(ntpTab);
        mEdgeToEdgeControllerImpl.handleWindowInsets(mView, SYSTEM_BARS_WINDOW_INSETS);
        assertTrue(mEdgeToEdgeControllerImpl.isDrawingToTopEdge());

        MockPadAdjuster mockPadAdjuster = new MockPadAdjuster();
        mEdgeToEdgeControllerImpl.registerAdjuster(mockPadAdjuster);
        mockPadAdjuster.checkInsets(/* expectedTop= */ TOP_INSET, /* expectedBottom= */ 0);

        // Switch to regular web page -> top inset on mockPadAdjuster should reset to 0.
        Tab webTab =
                createMockTab(
                        JUnitTestGURLs.URL_1,
                        /* isNativePage= */ false,
                        /* supportsTopEdgeToEdge= */ false);
        mEdgeToEdgeControllerImpl.onTabSwitched(webTab);
        mEdgeToEdgeControllerImpl.handleWindowInsets(mView, SYSTEM_BARS_WINDOW_INSETS);
        assertFalse(mEdgeToEdgeControllerImpl.isDrawingToTopEdge());
        mockPadAdjuster.checkInsets(/* expectedTop= */ 0, /* expectedBottom= */ 0);

        // Switch back to NTP -> top inset on mockPadAdjuster should be TOP_INSET again.
        mEdgeToEdgeControllerImpl.onTabSwitched(ntpTab);
        mEdgeToEdgeControllerImpl.handleWindowInsets(mView, SYSTEM_BARS_WINDOW_INSETS);
        assertTrue(mEdgeToEdgeControllerImpl.isDrawingToTopEdge());
        mockPadAdjuster.checkInsets(/* expectedTop= */ TOP_INSET, /* expectedBottom= */ 0);

        mEdgeToEdgeControllerImpl.unregisterAdjuster(mockPadAdjuster);

        // Unregistered adjusters should no longer receive updates when switching back to webTab.
        mEdgeToEdgeControllerImpl.onTabSwitched(webTab);
        mEdgeToEdgeControllerImpl.handleWindowInsets(mView, SYSTEM_BARS_WINDOW_INSETS);
        mockPadAdjuster.checkInsets(/* expectedTop= */ TOP_INSET, /* expectedBottom= */ 0);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.EDGE_TO_EDGE_TOP_INSET)
    public void testIsTopEdgeToEdgeEnabled_RequiresEdgeToEdgeEverywhere() {
        ShadowBuild.setManufacturer("fake_oem");
        EdgeToEdgeFieldTrialImpl.setEverywhereOverridesForTesting(
                "fake_oem", String.valueOf(VERSION_CODES.VANILLA_ICE_CREAM));
        assertFalse(EdgeToEdgeUtils.isEdgeToEdgeEverywhereEnabled());

        ChromeFeatureList.sEdgeToEdgeTopInsetEnableTopEdgeToEdge.setForTesting(true);
        assertFalse(
                "isTopEdgeToEdgeEnabled() should be false when edge-to-edge everywhere is"
                        + " disabled.",
                EdgeToEdgeUtils.isTopEdgeToEdgeEnabled());
    }

    @Test
    public void testRecordTopEligibility_PhoneGestureAndThreeButton_Eligible() {
        try (var watcher =
                HistogramWatcher.newBuilder()
                        .expectBooleanRecord("Android.EdgeToEdge.Top.Eligible", true)
                        .expectNoRecords("Android.EdgeToEdge.Top.IneligibilityReason")
                        .build()) {
            EdgeToEdgeUtils.setHas3ButtonNavBarForTesting(true);
            assertTrue(EdgeToEdgeUtils.recordTopEligibilityForEveryStart(mActivity));
        }
    }

    @Test
    @Config(qualifiers = "sw600dp")
    public void testRecordTopEligibility_Tablet_IneligibleFormFactor() {
        assertTrue(DeviceFormFactor.isNonMultiDisplayContextOnTablet(mActivity));
        try (var watcher =
                HistogramWatcher.newBuilder()
                        .expectBooleanRecord("Android.EdgeToEdge.Top.Eligible", false)
                        .expectIntRecord(
                                "Android.EdgeToEdge.Top.IneligibilityReason",
                                IneligibilityReason.FORM_FACTOR)
                        .build()) {
            assertFalse(EdgeToEdgeUtils.recordTopEligibilityForEveryStart(mActivity));
        }
    }

    @Test
    public void testRecordTopEligibility_Automotive_IneligibleDeviceType() {
        DeviceInfo.setIsAutomotiveForTesting(true);
        try (var watcher =
                HistogramWatcher.newBuilder()
                        .expectBooleanRecord("Android.EdgeToEdge.Top.Eligible", false)
                        .expectIntRecord(
                                "Android.EdgeToEdge.Top.IneligibilityReason",
                                IneligibilityReason.DEVICE_TYPE)
                        .build()) {
            assertFalse(EdgeToEdgeUtils.recordTopEligibilityForEveryStart(mActivity));
        }
    }

    @Test
    @EnableFeatures(ChromeFeatureList.EDGE_TO_EDGE_TOP_INSET + ":enable_top_edge_to_edge/true")
    public void testTopScalpPageLoadState_DefaultFixedScalp() {
        when(mTab.isNativePage()).thenReturn(false);
        mTabProvider.set(mTab);
        assertFalse(mEdgeToEdgeControllerImpl.isDrawingToTopEdge());

        try (var watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Android.EdgeToEdge.TopScalp.PageLoadState",
                        TopScalpPageLoadState.DEFAULT_FIXED_SCALP)) {
            mEdgeToEdgeControllerImpl
                    .getTabObserverForTesting()
                    .onPageLoadFinished(mTab, JUnitTestGURLs.URL_1);
        }
    }

    @Test
    @EnableFeatures(ChromeFeatureList.EDGE_TO_EDGE_TOP_INSET + ":enable_top_edge_to_edge/true")
    public void testTopScalpPageLoadState_OptedInScrollableScalp() {
        EdgeToEdgeUtils.setAlwaysDrawWebEdgeToEdgeForTesting(true);
        when(mTab.isNativePage()).thenReturn(false);
        mTabProvider.set(mTab);
        assertTrue(mEdgeToEdgeControllerImpl.isDrawingToTopEdge());

        try (var watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Android.EdgeToEdge.TopScalp.PageLoadState",
                        TopScalpPageLoadState.OPTED_IN_SCROLLABLE_SCALP)) {
            mEdgeToEdgeControllerImpl
                    .getTabObserverForTesting()
                    .onPageLoadFinished(mTab, JUnitTestGURLs.URL_1);
        }
    }

    @Test
    @EnableFeatures(ChromeFeatureList.EDGE_TO_EDGE_TOP_INSET + ":enable_top_edge_to_edge/true")
    public void testTopScalpPageLoadState_FullTopEdgeToEdgeNoScalp() {
        Tab customNtpTab =
                createMockTab(
                        JUnitTestGURLs.NTP_URL,
                        /* isNativePage= */ true,
                        /* supportsTopEdgeToEdge= */ true);
        mTabProvider.set(customNtpTab);
        assertTrue(mEdgeToEdgeControllerImpl.isDrawingToTopEdge());
        assertTrue(mEdgeToEdgeControllerImpl.tabShouldDrawFullTopEdgeToEdge());

        try (var watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Android.EdgeToEdge.TopScalp.PageLoadState",
                        TopScalpPageLoadState.FULL_TOP_EDGE_TO_EDGE_NO_SCALP)) {
            mEdgeToEdgeControllerImpl
                    .getTabObserverForTesting()
                    .onPageLoadFinished(customNtpTab, JUnitTestGURLs.NTP_URL);
        }
    }

    @Test
    @EnableFeatures(ChromeFeatureList.EDGE_TO_EDGE_TOP_INSET + ":enable_top_edge_to_edge/true")
    public void testTopScalpPageLoadState_CustomNtp_OptedInSuppressedByStatusIndicator() {
        Tab customNtpTab =
                createMockTab(
                        JUnitTestGURLs.NTP_URL,
                        /* isNativePage= */ true,
                        /* supportsTopEdgeToEdge= */ true);
        mTabProvider.set(customNtpTab);
        mEdgeToEdgeControllerImpl.setStatusIndicatorVisible(true);
        assertFalse(mEdgeToEdgeControllerImpl.isDrawingToTopEdge());

        try (var watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Android.EdgeToEdge.TopScalp.PageLoadState",
                        TopScalpPageLoadState.OPTED_IN_SUPPRESSED_BY_STATUS_INDICATOR)) {
            mEdgeToEdgeControllerImpl
                    .getTabObserverForTesting()
                    .onPageLoadFinished(customNtpTab, JUnitTestGURLs.NTP_URL);
        }
    }

    @Test
    @Config(qualifiers = "sw600dp")
    @EnableFeatures(ChromeFeatureList.EDGE_TO_EDGE_TOP_INSET + ":enable_top_edge_to_edge/true")
    public void testTopScalpPageLoadState_CustomNtp_OptedInSuppressedByUnsupportedConfig() {
        assertTrue(DeviceFormFactor.isNonMultiDisplayContextOnTablet(mActivity));
        Tab customNtpTab =
                createMockTab(
                        JUnitTestGURLs.NTP_URL,
                        /* isNativePage= */ true,
                        /* supportsTopEdgeToEdge= */ true);
        mTabProvider.set(customNtpTab);
        assertFalse(mEdgeToEdgeControllerImpl.isDrawingToTopEdge());

        try (var watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Android.EdgeToEdge.TopScalp.PageLoadState",
                        TopScalpPageLoadState.OPTED_IN_SUPPRESSED_BY_UNSUPPORTED_CONFIG)) {
            mEdgeToEdgeControllerImpl
                    .getTabObserverForTesting()
                    .onPageLoadFinished(customNtpTab, JUnitTestGURLs.NTP_URL);
        }
    }

    @Test
    @EnableFeatures(ChromeFeatureList.EDGE_TO_EDGE_TOP_INSET + ":enable_top_edge_to_edge/true")
    public void testTopScalpPageLoadState_DisabledInFullscreen() {
        EdgeToEdgeUtils.setAlwaysDrawWebEdgeToEdgeForTesting(true);
        when(mTab.isNativePage()).thenReturn(false);
        mTabProvider.set(mTab);
        doReturn(true).when(mFullscreenManager).getPersistentFullscreenMode();
        assertTrue(mEdgeToEdgeControllerImpl.isDrawingToTopEdge());

        try (var watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Android.EdgeToEdge.TopScalp.PageLoadState",
                        TopScalpPageLoadState.DISABLED_IN_FULLSCREEN)) {
            mEdgeToEdgeControllerImpl
                    .getTabObserverForTesting()
                    .onPageLoadFinished(mTab, JUnitTestGURLs.URL_1);
        }
    }

    @Test
    @EnableFeatures(ChromeFeatureList.EDGE_TO_EDGE_TOP_INSET + ":enable_top_edge_to_edge/true")
    public void testTopScalpPageLoadState_OptedInSuppressedByStatusIndicator() {
        EdgeToEdgeUtils.setAlwaysDrawWebEdgeToEdgeForTesting(true);
        when(mTab.isNativePage()).thenReturn(false);
        mTabProvider.set(mTab);
        mEdgeToEdgeControllerImpl.setStatusIndicatorVisible(true);
        assertFalse(mEdgeToEdgeControllerImpl.isDrawingToTopEdge());

        try (var watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Android.EdgeToEdge.TopScalp.PageLoadState",
                        TopScalpPageLoadState.OPTED_IN_SUPPRESSED_BY_STATUS_INDICATOR)) {
            mEdgeToEdgeControllerImpl
                    .getTabObserverForTesting()
                    .onPageLoadFinished(mTab, JUnitTestGURLs.URL_1);
        }
    }

    @Test
    @EnableFeatures(ChromeFeatureList.EDGE_TO_EDGE_TOP_INSET + ":enable_top_edge_to_edge/true")
    public void testTopScalpPageLoadState_NonOptedInWithStatusIndicator_DefaultFixedScalp() {
        EdgeToEdgeUtils.setAlwaysDrawWebEdgeToEdgeForTesting(false);
        when(mTab.isNativePage()).thenReturn(false);
        mTabProvider.set(mTab);
        mEdgeToEdgeControllerImpl.setStatusIndicatorVisible(true);
        assertFalse(mEdgeToEdgeControllerImpl.isDrawingToTopEdge());

        try (var watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Android.EdgeToEdge.TopScalp.PageLoadState",
                        TopScalpPageLoadState.DEFAULT_FIXED_SCALP)) {
            mEdgeToEdgeControllerImpl
                    .getTabObserverForTesting()
                    .onPageLoadFinished(mTab, JUnitTestGURLs.URL_1);
        }
    }

    @Test
    @Config(qualifiers = "sw600dp")
    @EnableFeatures(ChromeFeatureList.EDGE_TO_EDGE_TOP_INSET + ":enable_top_edge_to_edge/true")
    public void testTopScalpPageLoadState_OptedInSuppressedByUnsupportedConfig() {
        assertTrue(DeviceFormFactor.isNonMultiDisplayContextOnTablet(mActivity));
        EdgeToEdgeUtils.setAlwaysDrawWebEdgeToEdgeForTesting(true);
        when(mTab.isNativePage()).thenReturn(false);
        mTabProvider.set(mTab);
        assertFalse(mEdgeToEdgeControllerImpl.isDrawingToTopEdge());

        try (var watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Android.EdgeToEdge.TopScalp.PageLoadState",
                        TopScalpPageLoadState.OPTED_IN_SUPPRESSED_BY_UNSUPPORTED_CONFIG)) {
            mEdgeToEdgeControllerImpl
                    .getTabObserverForTesting()
                    .onPageLoadFinished(mTab, JUnitTestGURLs.URL_1);
        }
    }

    @Test
    @Config(qualifiers = "sw600dp")
    @EnableFeatures(ChromeFeatureList.EDGE_TO_EDGE_TOP_INSET + ":enable_top_edge_to_edge/true")
    public void testTopScalpPageLoadState_NonOptedInUnsupportedConfig_NotRecorded() {
        assertTrue(DeviceFormFactor.isNonMultiDisplayContextOnTablet(mActivity));
        EdgeToEdgeUtils.setAlwaysDrawWebEdgeToEdgeForTesting(false);
        when(mTab.isNativePage()).thenReturn(false);
        mTabProvider.set(mTab);

        try (var watcher =
                HistogramWatcher.newBuilder()
                        .expectNoRecords("Android.EdgeToEdge.TopScalp.PageLoadState")
                        .build()) {
            mEdgeToEdgeControllerImpl
                    .getTabObserverForTesting()
                    .onPageLoadFinished(mTab, JUnitTestGURLs.URL_1);
        }
    }

    @Test
    @EnableFeatures(ChromeFeatureList.EDGE_TO_EDGE_TOP_INSET + ":enable_top_edge_to_edge/true")
    public void testTopScalpPageLoadState_CustomTab_NotRecorded() {
        EdgeToEdgeUtils.setAlwaysDrawWebEdgeToEdgeForTesting(true);
        when(mTab.isNativePage()).thenReturn(false);
        when(mTab.isCustomTab()).thenReturn(true);
        mTabProvider.set(mTab);

        try (var watcher =
                HistogramWatcher.newBuilder()
                        .expectNoRecords("Android.EdgeToEdge.TopScalp.PageLoadState")
                        .build()) {
            mEdgeToEdgeControllerImpl
                    .getTabObserverForTesting()
                    .onPageLoadFinished(mTab, JUnitTestGURLs.URL_1);
        }
    }

    @Test
    @EnableFeatures(EDGE_TO_EDGE_TOP_INSET_REFACTOR_ONLY)
    public void testTopScalpPageLoadState_RefactorOnly_NotRecorded() {
        Tab customNtpTab =
                createMockTab(
                        JUnitTestGURLs.NTP_URL,
                        /* isNativePage= */ true,
                        /* supportsTopEdgeToEdge= */ true);
        mTabProvider.set(customNtpTab);

        try (var watcher =
                HistogramWatcher.newBuilder()
                        .expectNoRecords("Android.EdgeToEdge.TopScalp.PageLoadState")
                        .build()) {
            mEdgeToEdgeControllerImpl
                    .getTabObserverForTesting()
                    .onPageLoadFinished(customNtpTab, JUnitTestGURLs.NTP_URL);
        }
    }

    @Test
    @EnableFeatures(ChromeFeatureList.EDGE_TO_EDGE_TOP_INSET + ":enable_top_edge_to_edge/true")
    public void testGetViewportFit_NullNativeAndDefaultWebTab() {
        assertNull(EdgeToEdgeUtils.getViewportFit(null));

        // Destroyed non-native HTTP tab should return null rather than falling through to AUTO.
        Tab destroyedTab =
                createMockTab(
                        JUnitTestGURLs.HTTP_URL,
                        /* isNativePage= */ false,
                        /* supportsTopEdgeToEdge= */ false);
        when(destroyedTab.isDestroyed()).thenReturn(true);
        assertNull(EdgeToEdgeUtils.getViewportFit(destroyedTab));
        assertFalse(EdgeToEdgeUtils.isPageOptedIntoBottomEdgeToEdge(destroyedTab));
        assertFalse(EdgeToEdgeUtils.tabSupportsTopEdgeToEdge(destroyedTab));

        Tab defaultNtpTab =
                createMockTab(
                        JUnitTestGURLs.NTP_URL,
                        /* isNativePage= */ true,
                        /* supportsTopEdgeToEdge= */ false);
        assertNull(EdgeToEdgeUtils.getViewportFit(defaultNtpTab));

        Tab customNtpTab =
                createMockTab(
                        JUnitTestGURLs.NTP_URL,
                        /* isNativePage= */ true,
                        /* supportsTopEdgeToEdge= */ true);
        assertNull(EdgeToEdgeUtils.getViewportFit(customNtpTab));

        // Standard web tab with no SafeAreaInsetsTracker attached defaults to ViewportFit.AUTO.
        Tab webTab =
                createMockTab(
                        JUnitTestGURLs.HTTP_URL,
                        /* isNativePage= */ false,
                        /* supportsTopEdgeToEdge= */ false);
        assertNull(DisplayCutoutController.getSafeAreaInsetsTracker(webTab));
        assertEquals(ViewportFit.AUTO, (int) EdgeToEdgeUtils.getViewportFit(webTab));
        assertFalse(EdgeToEdgeUtils.isPageOptedIntoBottomEdgeToEdge(webTab));
        assertFalse(EdgeToEdgeUtils.tabSupportsTopEdgeToEdge(webTab));

        // setAlwaysDrawWebEdgeToEdgeForTesting forces edge-to-edge opt-in without altering
        // getViewportFit().
        EdgeToEdgeUtils.setAlwaysDrawWebEdgeToEdgeForTesting(true);
        assertEquals(ViewportFit.AUTO, (int) EdgeToEdgeUtils.getViewportFit(webTab));
        assertTrue(EdgeToEdgeUtils.isPageOptedIntoBottomEdgeToEdge(webTab));
        assertTrue(EdgeToEdgeUtils.tabSupportsTopEdgeToEdge(webTab));

        EdgeToEdgeUtils.setAlwaysDrawWebEdgeToEdgeForTesting(false);
        assertEquals(ViewportFit.AUTO, (int) EdgeToEdgeUtils.getViewportFit(webTab));
        assertFalse(EdgeToEdgeUtils.isPageOptedIntoBottomEdgeToEdge(webTab));
        assertFalse(EdgeToEdgeUtils.tabSupportsTopEdgeToEdge(webTab));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.EDGE_TO_EDGE_TOP_INSET + ":enable_top_edge_to_edge/true")
    public void testGetViewportFit_WithSafeAreaInsetsTracker() {
        Tab webTab =
                createMockTab(
                        JUnitTestGURLs.HTTP_URL,
                        /* isNativePage= */ false,
                        /* supportsTopEdgeToEdge= */ false);
        when(mDisplayCutoutDelegate.isDrawEdgeToEdgeEnabled()).thenReturn(true);
        DisplayCutoutController cutoutController =
                DisplayCutoutController.createForTab(webTab, mDisplayCutoutDelegate);
        assertNotNull(DisplayCutoutController.getSafeAreaInsetsTracker(webTab));

        // Before setViewportFit is ever called, tracker defaults to ViewportFit.AUTO.
        assertEquals(ViewportFit.AUTO, (int) EdgeToEdgeUtils.getViewportFit(webTab));
        assertFalse(EdgeToEdgeUtils.isPageOptedIntoBottomEdgeToEdge(webTab));
        assertFalse(EdgeToEdgeUtils.tabSupportsTopEdgeToEdge(webTab));

        cutoutController.setViewportFit(ViewportFit.CONTAIN);
        assertEquals(ViewportFit.CONTAIN, (int) EdgeToEdgeUtils.getViewportFit(webTab));
        assertFalse(EdgeToEdgeUtils.isPageOptedIntoBottomEdgeToEdge(webTab));
        assertFalse(EdgeToEdgeUtils.tabSupportsTopEdgeToEdge(webTab));

        cutoutController.setViewportFit(ViewportFit.COVER);
        assertEquals(ViewportFit.COVER, (int) EdgeToEdgeUtils.getViewportFit(webTab));
        assertTrue(EdgeToEdgeUtils.isPageOptedIntoBottomEdgeToEdge(webTab));
        assertTrue(EdgeToEdgeUtils.tabSupportsTopEdgeToEdge(webTab));

        // COVER_FORCED_BY_USER_AGENT is normalized to COVER.
        cutoutController.setViewportFit(ViewportFit.COVER_FORCED_BY_USER_AGENT);
        assertEquals(ViewportFit.COVER, (int) EdgeToEdgeUtils.getViewportFit(webTab));
        assertTrue(EdgeToEdgeUtils.isPageOptedIntoBottomEdgeToEdge(webTab));
        assertTrue(EdgeToEdgeUtils.tabSupportsTopEdgeToEdge(webTab));

        cutoutController.setViewportFit(ViewportFit.AUTO);
        assertEquals(ViewportFit.AUTO, (int) EdgeToEdgeUtils.getViewportFit(webTab));
        assertFalse(EdgeToEdgeUtils.isPageOptedIntoBottomEdgeToEdge(webTab));
        assertFalse(EdgeToEdgeUtils.tabSupportsTopEdgeToEdge(webTab));
    }

    // TODO: Verify that the value of the updated insets returned from the
    //  OnApplyWindowInsetsListener is correct.

    private static class MockPadAdjuster implements EdgeToEdgePadAdjuster {
        private int mBottomInset;
        private int mTopInset;

        MockPadAdjuster() {}

        @Override
        public void overrideBottomInset(int inset) {
            mBottomInset = inset;
        }

        @Override
        public void overrideTopInset(int inset) {
            mTopInset = inset;
        }

        @Override
        public void destroy() {}

        void checkInsets(int expectedTop, int expectedBottom) {
            assertEquals(
                    "The pad adjuster does not have the expected top inset.",
                    expectedTop,
                    mTopInset);
            assertEquals(
                    "The pad adjuster does not have the expected bottom inset.",
                    expectedBottom,
                    mBottomInset);
        }
    }

    private static class TestChangeObserver implements EdgeToEdgeSupplier.ChangeObserver {
        private int mBottomInset;
        private boolean mIsDrawingToEdge;
        private boolean mIsPageOptInToEdge;

        @Override
        public void onToEdgeChange(
                int bottomInset, boolean isDrawingToEdge, boolean isPageOptInToEdge) {
            mBottomInset = bottomInset;
            mIsDrawingToEdge = isDrawingToEdge;
            mIsPageOptInToEdge = isPageOptInToEdge;
        }

        void verify(
                String message,
                int bottomInset,
                boolean isDrawingToEdge,
                boolean isPageOptInToEdge) {
            assertEquals(message, bottomInset, mBottomInset);
            assertEquals(message, isDrawingToEdge, mIsDrawingToEdge);
            assertEquals(message, isPageOptInToEdge, mIsPageOptInToEdge);
        }
    }
}
