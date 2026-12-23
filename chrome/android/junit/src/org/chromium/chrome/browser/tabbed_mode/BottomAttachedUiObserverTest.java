// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tabbed_mode;

import static org.junit.Assert.assertEquals;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.doReturn;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import android.graphics.Color;
import android.os.Looper;

import androidx.annotation.ColorInt;
import androidx.annotation.Nullable;
import androidx.core.graphics.Insets;
import androidx.core.view.WindowInsetsCompat;
import androidx.test.core.app.ApplicationProvider;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.Shadows;

import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.SettableMonotonicObservableSupplier;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.chrome.browser.browser_controls.BottomControlsStacker;
import org.chromium.chrome.browser.browser_controls.BottomControlsStacker.LayerType;
import org.chromium.chrome.browser.browser_controls.BrowserControlsStateProvider;
import org.chromium.chrome.browser.browser_controls.BrowserControlsStateProvider.ControlsPosition;
import org.chromium.chrome.browser.compositor.overlay_panel.OverlayPanelStateProvider;
import org.chromium.chrome.browser.contextualsearch.ContextualSearchManager;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.keyboard_accessory.AccessorySheetVisualStateProvider;
import org.chromium.chrome.browser.keyboard_accessory.KeyboardAccessoryVisualStateProvider;
import org.chromium.chrome.browser.keyboard_accessory.ManualFillingComponent;
import org.chromium.chrome.browser.omnibox.suggestions.OmniboxSuggestionsVisualState;
import org.chromium.chrome.browser.overlay_panel.PanelState;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetContent;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController.SheetState;
import org.chromium.ui.insets.InsetObserver;

import java.util.Set;

@RunWith(BaseRobolectricTestRunner.class)
public class BottomAttachedUiObserverTest {
    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    private static final int TOP_CONTROLS_HEIGHT = 100;
    private static final int BOTTOM_CONTROLS_HEIGHT = 100;
    private static final int BOTTOM_CONTROLS_MIN_HEIGHT_MULTIPLE_LAYER = 80;
    private static final int BOTTOM_CHIN_HEIGHT = 60;
    private static final int BROWSER_CONTROLS_COLOR = Color.RED;
    private static final int OVERLAY_PANEL_COLOR = Color.BLUE;
    private static final int BOTTOM_SHEET_YELLOW = Color.YELLOW;
    private static final int BOTTOM_SHEET_CYAN = Color.CYAN;
    private static final int OMNIBOX_SUGGESTIONS_COLOR = Color.MAGENTA;
    private static final int OMNIBOX_SUGGESTIONS_COLOR_2 = Color.DKGRAY;
    private static final int KEYBOARD_ACCESSORY_COLOR = 0xFF444400; // dark yellow
    private static final int ACCESSORY_SHEET_COLOR = 0xFF440044; // purple

    private static final WindowInsetsCompat BOTTOM_NAV_BAR_INSETS =
            new WindowInsetsCompat.Builder()
                    .setInsets(
                            WindowInsetsCompat.Type.navigationBars(),
                            Insets.of(0, 0, 0, /* bottom= */ 100))
                    .build();
    private static final WindowInsetsCompat SIDE_NAV_BAR_INSETS =
            new WindowInsetsCompat.Builder()
                    .setInsets(
                            WindowInsetsCompat.Type.navigationBars(),
                            Insets.of(0, 0, /* right= */ 100, /* bottom= */ 0))
                    .build();
    private static final WindowInsetsCompat LEFT_SIDE_NAV_BAR_INSETS =
            new WindowInsetsCompat.Builder()
                    .setInsets(
                            WindowInsetsCompat.Type.navigationBars(),
                            Insets.of(/* left= */ 100, 0, 0, /* bottom= */ 0))
                    .build();
    private BottomAttachedUiObserver mBottomAttachedUiObserver;
    private TestBottomUiObserver mColorChangeObserver;

    @Mock private BottomControlsStacker mBottomControlsStacker;
    @Mock private BrowserControlsStateProvider mBrowserControlsStateProvider;

    private final SettableMonotonicObservableSupplier<ContextualSearchManager>
            mContextualSearchManagerSupplier = ObservableSuppliers.createMonotonic();
    @Mock private ContextualSearchManager mContextualSearchManager;

    private final SettableMonotonicObservableSupplier<OverlayPanelStateProvider>
            mOverlayPanelStateProviderSupplier = ObservableSuppliers.createMonotonic();
    @Mock private OverlayPanelStateProvider mOverlayPanelStateProvider;

    @Mock private BottomSheetController mBottomSheetController;
    @Mock private BottomSheetContent mSheetContent;

    @Mock private OmniboxSuggestionsVisualState mOmniboxSuggestionsVisualState;

    @Mock private ManualFillingComponent mManualFillingComponent;

    @Mock private KeyboardAccessoryVisualStateProvider mKeyboardAccessoryVisualStateProvider;
    private final SettableMonotonicObservableSupplier<KeyboardAccessoryVisualStateProvider>
            mKeyboardAccessoryVisualStateSupplier = ObservableSuppliers.createMonotonic();
    @Mock private AccessorySheetVisualStateProvider mAccessorySheetVisualStateProvider;
    private final SettableMonotonicObservableSupplier<AccessorySheetVisualStateProvider>
            mAccessorySheetVisualStateSupplier = ObservableSuppliers.createMonotonic();

    @Mock private InsetObserver mInsetObserver;

    @Before
    public void setUp() {
        when(mInsetObserver.getLastRawWindowInsets()).thenReturn(BOTTOM_NAV_BAR_INSETS);

        when(mContextualSearchManager.getOverlayPanelStateProviderSupplier())
                .thenReturn(mOverlayPanelStateProviderSupplier);

        doReturn(null).when(mBottomSheetController).getSheetBackgroundColor();
        when(mBottomSheetController.isFullWidth()).thenReturn(true);

        mContextualSearchManagerSupplier.set(mContextualSearchManager);
        mOverlayPanelStateProviderSupplier.set(mOverlayPanelStateProvider);
        when(mOverlayPanelStateProvider.isFullWidthSizePanel()).thenReturn(true);
        mKeyboardAccessoryVisualStateSupplier.set(mKeyboardAccessoryVisualStateProvider);
        mAccessorySheetVisualStateSupplier.set(mAccessorySheetVisualStateProvider);
        when(mManualFillingComponent.getKeyboardAccessoryVisualStateProvider())
                .thenReturn(mKeyboardAccessoryVisualStateSupplier);
        when(mManualFillingComponent.getAccessorySheetVisualStateProvider())
                .thenReturn(mAccessorySheetVisualStateSupplier);

        mBottomAttachedUiObserver =
                new BottomAttachedUiObserver(
                        ApplicationProvider.getApplicationContext(),
                        mBottomControlsStacker,
                        mBrowserControlsStateProvider,
                        mContextualSearchManagerSupplier,
                        mBottomSheetController,
                        mOmniboxSuggestionsVisualState,
                        mManualFillingComponent,
                        mInsetObserver);
        mBottomAttachedUiObserver.onInsetChanged();

        mColorChangeObserver = new TestBottomUiObserver();
        mBottomAttachedUiObserver.addObserver(mColorChangeObserver);

        // Ensure all observer callbacks are run, so that all observables are being properly
        // observed.
        Shadows.shadowOf(Looper.getMainLooper()).idle();
    }

    @Test
    public void testAdaptsColorToBrowserControls() {
        mColorChangeObserver.assertState(null, false);
        when(mBottomControlsStacker.hasVisibleLayersOtherThan(
                        eq(BottomControlsStacker.LayerType.BOTTOM_CHIN)))
                .thenReturn(true);

        // Show bottom controls.
        mBottomAttachedUiObserver.onBottomControlsBackgroundColorChanged(BROWSER_CONTROLS_COLOR);
        mBottomAttachedUiObserver.onBottomControlsHeightChanged(BOTTOM_CONTROLS_HEIGHT, 0);
        mColorChangeObserver.assertState(BROWSER_CONTROLS_COLOR, false);

        // Scroll off bottom controls partway.
        mBottomAttachedUiObserver.onControlsOffsetChanged(
                0, 0, false, BOTTOM_CONTROLS_HEIGHT / 2, 0, false, false, false);
        mColorChangeObserver.assertState(BROWSER_CONTROLS_COLOR, false);

        // Scroll off bottom controls fully.
        mBottomAttachedUiObserver.onControlsOffsetChanged(
                0, 0, false, BOTTOM_CONTROLS_HEIGHT, 0, false, false, false);
        mColorChangeObserver.assertState(null, false);

        // Scroll bottom controls back.
        mBottomAttachedUiObserver.onControlsOffsetChanged(0, 0, false, 0, 0, false, false, false);
        mColorChangeObserver.assertState(BROWSER_CONTROLS_COLOR, false);

        // Hide bottom controls.
        when(mBottomControlsStacker.hasVisibleLayersOtherThan(
                        eq(BottomControlsStacker.LayerType.BOTTOM_CHIN)))
                .thenReturn(false);
        mBottomAttachedUiObserver.onBottomControlsHeightChanged(0, 0);
        mColorChangeObserver.assertState(null, false);
    }

    @Test
    public void testAdaptsColorToBrowserControls_ignoresBottomChin() {
        mColorChangeObserver.assertState(null, false);
        when(mBottomControlsStacker.hasVisibleLayersOtherThan(
                        eq(BottomControlsStacker.LayerType.BOTTOM_CHIN)))
                .thenReturn(false);

        // Show bottom controls, but only with the bottom chin.
        mBottomAttachedUiObserver.onBottomControlsBackgroundColorChanged(BROWSER_CONTROLS_COLOR);
        mBottomAttachedUiObserver.onBottomControlsHeightChanged(BOTTOM_CHIN_HEIGHT, 0);
        mColorChangeObserver.assertState(null, false);
    }

    @Test
    public void testAdaptsColorToBrowserControls_bottomChinConstraint_bottomChinNonScrollable() {
        mColorChangeObserver.assertState(null, false);
        when(mBottomControlsStacker.hasVisibleLayersOtherThan(
                        eq(BottomControlsStacker.LayerType.BOTTOM_CHIN)))
                .thenReturn(true);

        when(mBottomControlsStacker.isLayerNonScrollable(
                        eq(BottomControlsStacker.LayerType.BOTTOM_CHIN)))
                .thenReturn(true);
        when(mBottomControlsStacker.hasNonScrollableLayersOtherThan(
                        eq(BottomControlsStacker.LayerType.BOTTOM_CHIN)))
                .thenReturn(false);

        // Show bottom controls, bottom chin is non-scrollable.
        mBottomAttachedUiObserver.onBottomControlsBackgroundColorChanged(BROWSER_CONTROLS_COLOR);
        mBottomAttachedUiObserver.onBottomControlsHeightChanged(
                BOTTOM_CONTROLS_HEIGHT, BOTTOM_CHIN_HEIGHT);
        mColorChangeObserver.assertState(BROWSER_CONTROLS_COLOR, false);

        // Scroll off bottom controls fully. Browser controls should no longer be used.
        mBottomAttachedUiObserver.onControlsOffsetChanged(
                0,
                0,
                false,
                BOTTOM_CONTROLS_HEIGHT - BOTTOM_CHIN_HEIGHT,
                BOTTOM_CHIN_HEIGHT,
                false,
                false,
                false);
        mColorChangeObserver.assertState(null, false);
    }

    @Test
    public void testAdaptsColorToBrowserControls_bottomChinConstraint_multipleNonScrollableLayer() {
        mColorChangeObserver.assertState(null, false);
        when(mBottomControlsStacker.hasVisibleLayersOtherThan(
                        eq(BottomControlsStacker.LayerType.BOTTOM_CHIN)))
                .thenReturn(true);

        when(mBottomControlsStacker.isLayerNonScrollable(
                        eq(BottomControlsStacker.LayerType.BOTTOM_CHIN)))
                .thenReturn(true);
        when(mBottomControlsStacker.hasNonScrollableLayersOtherThan(
                        eq(BottomControlsStacker.LayerType.BOTTOM_CHIN)))
                .thenReturn(true);

        // Show bottom controls, but only with the bottom chin. Color should be null.
        mBottomAttachedUiObserver.onBottomControlsBackgroundColorChanged(BROWSER_CONTROLS_COLOR);
        mBottomAttachedUiObserver.onBottomControlsHeightChanged(
                BOTTOM_CONTROLS_HEIGHT, BOTTOM_CONTROLS_MIN_HEIGHT_MULTIPLE_LAYER);
        mColorChangeObserver.assertState(BROWSER_CONTROLS_COLOR, false);

        // Scroll off bottom controls fully. Browser controls should still be used.
        mBottomAttachedUiObserver.onControlsOffsetChanged(
                0,
                0,
                false,
                BOTTOM_CONTROLS_HEIGHT - BOTTOM_CONTROLS_MIN_HEIGHT_MULTIPLE_LAYER,
                BOTTOM_CONTROLS_MIN_HEIGHT_MULTIPLE_LAYER,
                false,
                false,
                false);
        mColorChangeObserver.assertState(BROWSER_CONTROLS_COLOR, false);
    }

    @Test
    public void testAdaptsColorToBrowserControls_bottomChinConstraint_bottomChinScrollable() {
        mColorChangeObserver.assertState(null, false);
        when(mBottomControlsStacker.hasVisibleLayersOtherThan(
                        eq(BottomControlsStacker.LayerType.BOTTOM_CHIN)))
                .thenReturn(true);

        when(mBottomControlsStacker.isLayerNonScrollable(
                        eq(BottomControlsStacker.LayerType.BOTTOM_CHIN)))
                .thenReturn(false);
        when(mBottomControlsStacker.hasNonScrollableLayersOtherThan(
                        eq(BottomControlsStacker.LayerType.BOTTOM_CHIN)))
                .thenReturn(false);

        // Show bottom controls. Color should be BROWSER_CONTROLS_COLOR.
        mBottomAttachedUiObserver.onBottomControlsBackgroundColorChanged(BROWSER_CONTROLS_COLOR);
        mBottomAttachedUiObserver.onBottomControlsHeightChanged(BOTTOM_CONTROLS_HEIGHT, 0);
        mColorChangeObserver.assertState(BROWSER_CONTROLS_COLOR, false);

        // Scroll off bottom controls fully. Browser controls should no longer be used.
        mBottomAttachedUiObserver.onControlsOffsetChanged(
                0, 0, false, BOTTOM_CONTROLS_HEIGHT, 0, false, false, false);
        mColorChangeObserver.assertState(null, false);
    }

    @Test
    public void testAdaptsColorToBrowserControls_bottomChinConstraint_bottomChinOnly() {
        mColorChangeObserver.assertState(null, false);
        when(mBottomControlsStacker.isLayerNonScrollable(
                        eq(BottomControlsStacker.LayerType.BOTTOM_CHIN)))
                .thenReturn(true);
        when(mBottomControlsStacker.hasNonScrollableLayersOtherThan(
                        eq(BottomControlsStacker.LayerType.BOTTOM_CHIN)))
                .thenReturn(false);

        // Assume some other browser controls were visible, but then is removed.
        when(mBottomControlsStacker.hasVisibleLayersOtherThan(
                        eq(BottomControlsStacker.LayerType.BOTTOM_CHIN)))
                .thenReturn(true);
        mBottomAttachedUiObserver.onBottomControlsBackgroundColorChanged(BROWSER_CONTROLS_COLOR);
        mBottomAttachedUiObserver.onBottomControlsHeightChanged(
                BOTTOM_CONTROLS_HEIGHT, BOTTOM_CHIN_HEIGHT);
        mColorChangeObserver.assertState(BROWSER_CONTROLS_COLOR, false);

        // Then the control is removed, the chin is set as the only layer
        when(mBottomControlsStacker.hasVisibleLayersOtherThan(
                        eq(BottomControlsStacker.LayerType.BOTTOM_CHIN)))
                .thenReturn(false);
        mBottomAttachedUiObserver.onBottomControlsHeightChanged(
                BOTTOM_CHIN_HEIGHT, BOTTOM_CHIN_HEIGHT);
        mColorChangeObserver.assertState(null, false);
    }

    @Test
    public void
            testAdaptsColorToBrowserControls_bottomChinConstraint_otherNonScrollableLayerOnly() {
        mColorChangeObserver.assertState(null, false);
        when(mBottomControlsStacker.hasVisibleLayersOtherThan(
                        eq(BottomControlsStacker.LayerType.BOTTOM_CHIN)))
                .thenReturn(true);

        when(mBottomControlsStacker.isLayerNonScrollable(
                        eq(BottomControlsStacker.LayerType.BOTTOM_CHIN)))
                .thenReturn(false);
        when(mBottomControlsStacker.hasNonScrollableLayersOtherThan(
                        eq(BottomControlsStacker.LayerType.BOTTOM_CHIN)))
                .thenReturn(true);

        // Show bottom controls. Color should be BROWSER_CONTROLS_COLOR.
        mBottomAttachedUiObserver.onBottomControlsBackgroundColorChanged(BROWSER_CONTROLS_COLOR);
        mBottomAttachedUiObserver.onBottomControlsHeightChanged(BOTTOM_CONTROLS_HEIGHT, 80);
        mColorChangeObserver.assertState(BROWSER_CONTROLS_COLOR, false);

        // Scroll off bottom controls fully (simulating offset change before height sync). Browser
        // controls should still be used.
        mBottomAttachedUiObserver.onControlsOffsetChanged(0, 0, false, 20, 80, false, false, false);
        mColorChangeObserver.assertState(BROWSER_CONTROLS_COLOR, false);
    }

    @Test
    public void testSetOverlayPanelObserver() {
        verify(mOverlayPanelStateProvider).addObserver(eq(mBottomAttachedUiObserver));

        mOverlayPanelStateProviderSupplier.set(
                org.mockito.Mockito.mock(OverlayPanelStateProvider.class));
        verify(mOverlayPanelStateProvider).removeObserver(eq(mBottomAttachedUiObserver));
    }

    @Test
    public void testAdaptsColorToOverlayPanel() {
        mBottomAttachedUiObserver.onOverlayPanelStateChanged(
                PanelState.CLOSED, OVERLAY_PANEL_COLOR);
        mColorChangeObserver.assertState(null, false);

        mBottomAttachedUiObserver.onOverlayPanelStateChanged(
                PanelState.PEEKED, OVERLAY_PANEL_COLOR);
        mColorChangeObserver.assertState(OVERLAY_PANEL_COLOR, false);

        mBottomAttachedUiObserver.onOverlayPanelStateChanged(
                PanelState.EXPANDED, OVERLAY_PANEL_COLOR);
        mColorChangeObserver.assertState(null, false);

        mBottomAttachedUiObserver.onOverlayPanelStateChanged(
                PanelState.MAXIMIZED, OVERLAY_PANEL_COLOR);
        mColorChangeObserver.assertState(null, false);

        mBottomAttachedUiObserver.onOverlayPanelStateChanged(
                PanelState.PEEKED, OVERLAY_PANEL_COLOR);
        mColorChangeObserver.assertState(OVERLAY_PANEL_COLOR, false);

        mBottomAttachedUiObserver.onOverlayPanelStateChanged(
                PanelState.CLOSED, OVERLAY_PANEL_COLOR);
        mColorChangeObserver.assertState(null, false);
    }

    @Test
    public void testAdaptsColorToOverlayPanel_doesNotCoverFullWidth_drawingEdgeToEdge() {
        when(mOverlayPanelStateProvider.isFullWidthSizePanel()).thenReturn(false, false);
        mBottomAttachedUiObserver.onOverlayPanelStateChanged(
                PanelState.CLOSED, OVERLAY_PANEL_COLOR);
        mColorChangeObserver.assertState(null, false);

        mBottomAttachedUiObserver.onOverlayPanelStateChanged(
                PanelState.PEEKED, OVERLAY_PANEL_COLOR);
        mColorChangeObserver.assertState(null, false);

        mBottomAttachedUiObserver.onOverlayPanelStateChanged(
                PanelState.CLOSED, OVERLAY_PANEL_COLOR);
        mColorChangeObserver.assertState(null, false);
    }

    @Test
    public void testOverlayPanelColor_overriddenByBottomControls() {
        mColorChangeObserver.assertState(null, false);

        // Show overlay panel.
        mBottomAttachedUiObserver.onOverlayPanelStateChanged(
                PanelState.PEEKED, OVERLAY_PANEL_COLOR);
        mColorChangeObserver.assertState(OVERLAY_PANEL_COLOR, false);

        // Show bottom controls with layers other than chin.
        when(mBottomControlsStacker.hasVisibleLayersOtherThan(
                        eq(BottomControlsStacker.LayerType.BOTTOM_CHIN)))
                .thenReturn(true);
        doReturn(ControlsPosition.BOTTOM).when(mBrowserControlsStateProvider).getControlsPosition();
        mBottomAttachedUiObserver.onBottomControlsBackgroundColorChanged(BROWSER_CONTROLS_COLOR);
        mBottomAttachedUiObserver.onBottomControlsHeightChanged(BOTTOM_CONTROLS_HEIGHT, 0);

        // Overlay panel color is overridden by browser controls.
        mColorChangeObserver.assertState(BROWSER_CONTROLS_COLOR, false);
    }

    @Test
    public void testOverlayPanelColor_notOverriddenByBottomChinOnly() {
        mColorChangeObserver.assertState(null, false);

        // Show overlay panel.
        mBottomAttachedUiObserver.onOverlayPanelStateChanged(
                PanelState.PEEKED, OVERLAY_PANEL_COLOR);
        mColorChangeObserver.assertState(OVERLAY_PANEL_COLOR, false);

        // Show bottom controls with only chin.
        when(mBottomControlsStacker.hasVisibleLayersOtherThan(
                        eq(BottomControlsStacker.LayerType.BOTTOM_CHIN)))
                .thenReturn(false);
        doReturn(ControlsPosition.BOTTOM).when(mBrowserControlsStateProvider).getControlsPosition();
        mBottomAttachedUiObserver.onBottomControlsBackgroundColorChanged(BROWSER_CONTROLS_COLOR);
        mBottomAttachedUiObserver.onBottomControlsHeightChanged(BOTTOM_CHIN_HEIGHT, 0);

        // Overlay panel color is NOT overridden because only chin is visible.
        mColorChangeObserver.assertState(OVERLAY_PANEL_COLOR, false);
    }

    @Test
    public void testAdaptsColorToBottomSheet() {
        doReturn(null).when(mBottomSheetController).getSheetBackgroundColor();
        mBottomAttachedUiObserver.onSheetContentChanged(mSheetContent);
        mColorChangeObserver.assertState(null, false);

        openBottomSheet();
        mColorChangeObserver.assertState(null, false);
        dismissBottomSheet();
        mColorChangeObserver.assertState(null, false);

        doReturn(BOTTOM_SHEET_CYAN).when(mBottomSheetController).getSheetBackgroundColor();
        mBottomAttachedUiObserver.onSheetContentChanged(mSheetContent);
        openBottomSheet();
        mColorChangeObserver.assertState(BOTTOM_SHEET_CYAN, false);
        dismissBottomSheet();
        mColorChangeObserver.assertState(null, false);

        doReturn(BOTTOM_SHEET_YELLOW).when(mBottomSheetController).getSheetBackgroundColor();
        mBottomAttachedUiObserver.onSheetContentChanged(mSheetContent);
        mColorChangeObserver.assertState(null, false);

        openBottomSheet();
        mColorChangeObserver.assertState(BOTTOM_SHEET_YELLOW, false);
        doReturn(BOTTOM_SHEET_CYAN).when(mBottomSheetController).getSheetBackgroundColor();
        mBottomAttachedUiObserver.onSheetContentChanged(mSheetContent);
        mColorChangeObserver.assertState(BOTTOM_SHEET_CYAN, false);
        dismissBottomSheet();
        mColorChangeObserver.assertState(null, false);
    }

    @Test
    public void testAdaptsColorToBottomSheet_anchorToBrowserControls_onlyChinAndSheet() {
        when(mBottomSheetController.isFullWidth()).thenReturn(true);
        when(mBottomControlsStacker.isLayerVisible(eq(LayerType.BOTTOM_CHIN))).thenReturn(true);
        when(mBottomControlsStacker.hasVisibleLayersOtherThan(
                        eq(Set.of(LayerType.BOTTOM_CHIN, LayerType.BOTTOM_SHEET))))
                .thenReturn(false);
        when(mBottomSheetController.isAnchoredToBottomControls()).thenReturn(true);

        doReturn(BOTTOM_SHEET_YELLOW).when(mBottomSheetController).getSheetBackgroundColor();
        mBottomAttachedUiObserver.onSheetContentChanged(mSheetContent);
        mColorChangeObserver.assertColor(null).assertForceShowDivider(false);

        peekBottomSheet();
        mColorChangeObserver.assertColor(BOTTOM_SHEET_YELLOW).assertForceShowDivider(false);
        dismissBottomSheet();
        mColorChangeObserver.assertColor(null).assertForceShowDivider(false);
    }

    @Test
    public void testAdaptsColorToBottomSheet_doesNotCoverFullWidth() {
        when(mBottomSheetController.isFullWidth()).thenReturn(false, false);
        when(mBottomControlsStacker.isLayerVisible(eq(LayerType.BOTTOM_CHIN))).thenReturn(false);

        doReturn(BOTTOM_SHEET_YELLOW).when(mBottomSheetController).getSheetBackgroundColor();
        mBottomAttachedUiObserver.onSheetContentChanged(mSheetContent);
        mColorChangeObserver.assertState(null, false);

        openBottomSheet();
        mColorChangeObserver.assertState(BOTTOM_SHEET_YELLOW, true);
        dismissBottomSheet();
        mColorChangeObserver.assertState(null, false);
    }

    @Test
    public void testAdaptsColorToBottomSheet_doesNotCoverFullWidth_withBottomChin() {
        when(mBottomSheetController.isFullWidth()).thenReturn(false, false);
        when(mBottomControlsStacker.isLayerVisible(eq(LayerType.BOTTOM_CHIN))).thenReturn(true);

        doReturn(BOTTOM_SHEET_YELLOW).when(mBottomSheetController).getSheetBackgroundColor();
        mBottomAttachedUiObserver.onSheetContentChanged(mSheetContent);
        mColorChangeObserver.assertState(null, false);

        openBottomSheet();
        mColorChangeObserver.assertState(null, false);
        dismissBottomSheet();
        mColorChangeObserver.assertState(null, false);
    }

    @Test
    public void testAdaptsColorToBottomSheet_doesNotCoverFullWidth_withoutBottomChin() {
        when(mBottomSheetController.isFullWidth()).thenReturn(false);
        when(mBottomControlsStacker.isLayerVisible(eq(LayerType.BOTTOM_CHIN))).thenReturn(false);

        doReturn(BOTTOM_SHEET_YELLOW).when(mBottomSheetController).getSheetBackgroundColor();
        mBottomAttachedUiObserver.onSheetContentChanged(mSheetContent);
        mColorChangeObserver.assertState(null, false);

        openBottomSheet();
        mColorChangeObserver.assertState(BOTTOM_SHEET_YELLOW, true);
        dismissBottomSheet();
        mColorChangeObserver.assertState(null, false);
    }

    @Test
    public void testAdaptsColorToBottomSheet_anchorToBrowserControls_fullWidthNoControls() {
        when(mBottomSheetController.isFullWidth()).thenReturn(true);
        when(mBottomControlsStacker.isLayerVisible(eq(LayerType.BOTTOM_CHIN))).thenReturn(false);
        when(mBottomControlsStacker.hasVisibleLayersOtherThan(eq(LayerType.BOTTOM_CHIN)))
                .thenReturn(false);

        doReturn(BOTTOM_SHEET_YELLOW).when(mBottomSheetController).getSheetBackgroundColor();
        mBottomAttachedUiObserver.onSheetContentChanged(mSheetContent);
        mColorChangeObserver.assertColor(null).assertForceShowDivider(false);

        peekBottomSheet();
        mColorChangeObserver.assertColor(BOTTOM_SHEET_YELLOW).assertForceShowDivider(false);
        dismissBottomSheet();
        mColorChangeObserver.assertColor(null).assertForceShowDivider(false);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_BOTTOM_BAR)
    public void
            testAdaptsColorToBottomSheet_anchorToBrowserControls_fullWidthExpandedWithControls() {
        when(mBottomSheetController.isFullWidth()).thenReturn(true);
        when(mBottomControlsStacker.isLayerVisible(eq(LayerType.BOTTOM_CHIN))).thenReturn(true);
        when(mBottomControlsStacker.hasVisibleLayersOtherThan(
                        eq(BottomControlsStacker.LayerType.BOTTOM_CHIN)))
                .thenReturn(true);
        when(mBottomControlsStacker.hasVisibleLayersOtherThan(
                        eq(Set.of(LayerType.BOTTOM_CHIN, LayerType.BOTTOM_SHEET))))
                .thenReturn(true);
        when(mBottomSheetController.isAnchoredToBottomControls()).thenReturn(true);
        doReturn(BOTTOM_SHEET_YELLOW).when(mBottomSheetController).getSheetBackgroundColor();
        mBottomAttachedUiObserver.onBottomControlsBackgroundColorChanged(BROWSER_CONTROLS_COLOR);
        mBottomAttachedUiObserver.onBottomControlsHeightChanged(BOTTOM_CONTROLS_HEIGHT, 0);
        mBottomAttachedUiObserver.onSheetContentChanged(mSheetContent);

        // Sheet is not visible yet. Bottom attached color defaults to bottom controls color.
        mColorChangeObserver.assertColor(BROWSER_CONTROLS_COLOR).assertForceShowDivider(false);

        doReturn(SheetState.FULL).when(mBottomSheetController).getSheetState();
        mBottomAttachedUiObserver.onSheetStateChanged(SheetState.FULL, 0);

        // Although the bottom sheet is fully expanded, it is anchored above other visible bottom
        // controls (e.g., bottom toolbar). Therefore, the bottom sheet color (yellow) is ignored,
        // and the observer falls back to the bottom controls color.
        mColorChangeObserver.assertColor(BROWSER_CONTROLS_COLOR).assertForceShowDivider(false);
        dismissBottomSheet();

        // Sheet is dismissed. Color remains bottom controls color.
        mColorChangeObserver.assertColor(BROWSER_CONTROLS_COLOR).assertForceShowDivider(false);
    }

    @Test
    public void testAdaptsColorToBottomSheet_anchorToBrowserControls_fullWidthOnBottomChin() {
        when(mBottomSheetController.isFullWidth()).thenReturn(true);
        when(mBottomControlsStacker.isLayerVisible(eq(LayerType.BOTTOM_CHIN))).thenReturn(true);
        when(mBottomControlsStacker.hasVisibleLayersOtherThan(eq(LayerType.BOTTOM_CHIN)))
                .thenReturn(false);

        doReturn(BOTTOM_SHEET_YELLOW).when(mBottomSheetController).getSheetBackgroundColor();
        mBottomAttachedUiObserver.onSheetContentChanged(mSheetContent);
        mColorChangeObserver.assertColor(null).assertForceShowDivider(false);

        peekBottomSheet();
        mColorChangeObserver.assertColor(BOTTOM_SHEET_YELLOW).assertForceShowDivider(false);
        dismissBottomSheet();
        mColorChangeObserver.assertColor(null).assertForceShowDivider(false);
    }

    @Test
    public void testAdaptsColorToBottomSheet_anchorToBrowserControls_fullWidthOnOtherControls() {
        when(mBottomSheetController.isFullWidth()).thenReturn(true);
        when(mBottomControlsStacker.isLayerVisible(eq(LayerType.BOTTOM_CHIN))).thenReturn(true);
        when(mBottomControlsStacker.hasVisibleLayersOtherThan(eq(LayerType.BOTTOM_CHIN)))
                .thenReturn(true);
        when(mBottomControlsStacker.hasVisibleLayersOtherThan(
                        eq(Set.of(LayerType.BOTTOM_CHIN, LayerType.BOTTOM_SHEET))))
                .thenReturn(true);

        doReturn(BOTTOM_SHEET_YELLOW).when(mBottomSheetController).getSheetBackgroundColor();
        mBottomAttachedUiObserver.onBottomControlsBackgroundColorChanged(BROWSER_CONTROLS_COLOR);
        mBottomAttachedUiObserver.onBottomControlsHeightChanged(BOTTOM_CONTROLS_HEIGHT, 0);
        mBottomAttachedUiObserver.onSheetContentChanged(mSheetContent);
        mColorChangeObserver.assertColor(BROWSER_CONTROLS_COLOR).assertForceShowDivider(false);

        peekBottomSheet();
        mColorChangeObserver.assertColor(BROWSER_CONTROLS_COLOR).assertForceShowDivider(false);
        dismissBottomSheet();
        mColorChangeObserver.assertColor(BROWSER_CONTROLS_COLOR).assertForceShowDivider(false);
    }

    @Test
    public void testAdaptsColorToBottomSheet_anchorToBrowserControls_notFullWidthNoControls() {
        when(mBottomSheetController.isFullWidth()).thenReturn(false);
        when(mBottomControlsStacker.isLayerVisible(eq(LayerType.BOTTOM_CHIN))).thenReturn(false);
        when(mBottomControlsStacker.hasVisibleLayersOtherThan(eq(LayerType.BOTTOM_CHIN)))
                .thenReturn(false);

        doReturn(BOTTOM_SHEET_YELLOW).when(mBottomSheetController).getSheetBackgroundColor();
        mBottomAttachedUiObserver.onSheetContentChanged(mSheetContent);
        mColorChangeObserver.assertColor(null).assertForceShowDivider(false);

        peekBottomSheet();
        mColorChangeObserver.assertColor(BOTTOM_SHEET_YELLOW).assertForceShowDivider(true);
        dismissBottomSheet();
        mColorChangeObserver.assertColor(null).assertForceShowDivider(false);
    }

    @Test
    public void testAdaptsColorToBottomSheet_anchorToBrowserControls_notFullWidthWithChin() {
        when(mBottomSheetController.isFullWidth()).thenReturn(false);
        when(mBottomControlsStacker.isLayerVisible(eq(LayerType.BOTTOM_CHIN))).thenReturn(true);
        when(mBottomControlsStacker.hasVisibleLayersOtherThan(eq(LayerType.BOTTOM_CHIN)))
                .thenReturn(false);

        doReturn(BOTTOM_SHEET_YELLOW).when(mBottomSheetController).getSheetBackgroundColor();
        mBottomAttachedUiObserver.onSheetContentChanged(mSheetContent);
        mColorChangeObserver.assertColor(null).assertForceShowDivider(false);

        peekBottomSheet();
        mColorChangeObserver.assertColor(BOTTOM_SHEET_YELLOW).assertForceShowDivider(true);
        dismissBottomSheet();
        mColorChangeObserver.assertColor(null).assertForceShowDivider(false);
    }

    @Test
    public void testAdaptsColorToBottomSheet_anchorToBrowserControls_notFullWidthOtherControls() {
        when(mBottomSheetController.isFullWidth()).thenReturn(false);
        when(mBottomControlsStacker.isLayerVisible(eq(LayerType.BOTTOM_CHIN))).thenReturn(true);
        when(mBottomControlsStacker.hasVisibleLayersOtherThan(eq(LayerType.BOTTOM_CHIN)))
                .thenReturn(true);
        when(mBottomControlsStacker.hasVisibleLayersOtherThan(
                        eq(Set.of(LayerType.BOTTOM_CHIN, LayerType.BOTTOM_SHEET))))
                .thenReturn(true);

        doReturn(BOTTOM_SHEET_YELLOW).when(mBottomSheetController).getSheetBackgroundColor();
        mBottomAttachedUiObserver.onBottomControlsBackgroundColorChanged(BROWSER_CONTROLS_COLOR);
        mBottomAttachedUiObserver.onBottomControlsHeightChanged(BOTTOM_CONTROLS_HEIGHT, 0);
        mBottomAttachedUiObserver.onSheetContentChanged(mSheetContent);
        mColorChangeObserver.assertColor(BROWSER_CONTROLS_COLOR).assertForceShowDivider(false);

        peekBottomSheet();
        mColorChangeObserver.assertColor(BROWSER_CONTROLS_COLOR).assertForceShowDivider(false);
        dismissBottomSheet();
        mColorChangeObserver.assertColor(BROWSER_CONTROLS_COLOR).assertForceShowDivider(false);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_BOTTOM_BAR)
    public void testBugReproduction_stuckColor() {
        // 1. AndroidBottomBar enabled (done via annotation)
        // 2. Mock bottom controls (bottom bar) visible and colored.
        when(mBottomControlsStacker.isLayerVisible(eq(LayerType.BOTTOM_CHIN))).thenReturn(true);
        when(mBottomControlsStacker.hasVisibleLayersOtherThan(
                        eq(BottomControlsStacker.LayerType.BOTTOM_CHIN)))
                .thenReturn(true);
        when(mBottomControlsStacker.hasVisibleLayersOtherThan(
                        eq(Set.of(LayerType.BOTTOM_CHIN, LayerType.BOTTOM_SHEET))))
                .thenReturn(true);

        // Set bottom controls color (e.g. Red, representing the theme color).
        mBottomAttachedUiObserver.onBottomControlsBackgroundColorChanged(Color.RED);
        mBottomAttachedUiObserver.onBottomControlsHeightChanged(BOTTOM_CONTROLS_HEIGHT, 0);

        // Initially, bottom controls are visible, so color should be Red.
        mColorChangeObserver.assertColor(Color.RED);

        // 3. Bottom sheet appears (peeked), colored (same color, Red).
        when(mBottomSheetController.isFullWidth()).thenReturn(true);
        when(mBottomSheetController.isAnchoredToBottomControls()).thenReturn(true);
        doReturn(Color.RED).when(mBottomSheetController).getSheetBackgroundColor();
        mBottomAttachedUiObserver.onSheetContentChanged(mSheetContent);
        peekBottomSheet();

        // Should still use bottom controls color (Red).
        mColorChangeObserver.assertColor(Color.RED);

        // 4. Navigate to a new page -> Bottom sheet dismissed.
        dismissBottomSheet();

        // Color should still be Red (because bottom controls are still visible).
        mColorChangeObserver.assertColor(Color.RED);

        // 5. Bottom controls scrolled off.
        mBottomAttachedUiObserver.onControlsOffsetChanged(
                0, 0, false, BOTTOM_CONTROLS_HEIGHT, 0, false, false, false);

        // Now that bottom controls are scrolled off, and bottom sheet is dismissed,
        // the color should become null.
        mColorChangeObserver.assertColor(null);
    }

    @Test
    public void testAdaptsColorToBottomSheet_anchorToBrowserControls_peekedWithOtherControls() {
        when(mBottomSheetController.isFullWidth()).thenReturn(true);
        when(mBottomControlsStacker.isLayerVisible(eq(LayerType.BOTTOM_CHIN))).thenReturn(true);
        when(mBottomControlsStacker.hasVisibleLayersOtherThan(eq(LayerType.BOTTOM_CHIN)))
                .thenReturn(true);
        when(mBottomControlsStacker.hasVisibleLayersOtherThan(
                        eq(Set.of(LayerType.BOTTOM_CHIN, LayerType.BOTTOM_SHEET))))
                .thenReturn(true);

        mBottomAttachedUiObserver.onBottomControlsBackgroundColorChanged(BROWSER_CONTROLS_COLOR);
        mBottomAttachedUiObserver.onBottomControlsHeightChanged(BOTTOM_CONTROLS_HEIGHT, 0);
        mBottomAttachedUiObserver.onControlsOffsetChanged(
                0, 0, false, BOTTOM_CONTROLS_HEIGHT, 0, false, false, false);
        mColorChangeObserver.assertColor(null).assertForceShowDivider(false);

        doReturn(BOTTOM_SHEET_YELLOW).when(mBottomSheetController).getSheetBackgroundColor();
        mBottomAttachedUiObserver.onSheetContentChanged(mSheetContent);

        peekBottomSheet();
        mColorChangeObserver.assertColor(BROWSER_CONTROLS_COLOR).assertForceShowDivider(false);

        openBottomSheet();
        mColorChangeObserver.assertColor(BOTTOM_SHEET_YELLOW).assertForceShowDivider(false);

        mBottomAttachedUiObserver.onControlsOffsetChanged(0, 0, false, 0, 0, false, false, false);
        dismissBottomSheet();
        mColorChangeObserver.assertColor(BROWSER_CONTROLS_COLOR).assertForceShowDivider(false);
    }

    @Test
    public void testAdaptsToInsetChanges() {
        verify(mInsetObserver).addObserver(eq(mBottomAttachedUiObserver));

        // Navbar is present at the bottom.
        when(mInsetObserver.getLastRawWindowInsets()).thenReturn(BOTTOM_NAV_BAR_INSETS);
        mBottomAttachedUiObserver.onInsetChanged();
        mColorChangeObserver.assertState(null, false);

        // Show the keyboard accessory to set a color.
        mBottomAttachedUiObserver.onKeyboardAccessoryVisualStateChanged(
                /* visible= */ true, KEYBOARD_ACCESSORY_COLOR);
        mColorChangeObserver.assertState(KEYBOARD_ACCESSORY_COLOR, false);

        // Shift navbar to the side.
        when(mInsetObserver.getLastRawWindowInsets()).thenReturn(SIDE_NAV_BAR_INSETS);
        mBottomAttachedUiObserver.onInsetChanged();
        mColorChangeObserver.assertState(null, false);

        // Return navbar to the bottom.
        when(mInsetObserver.getLastRawWindowInsets()).thenReturn(BOTTOM_NAV_BAR_INSETS);
        mBottomAttachedUiObserver.onInsetChanged();
        mColorChangeObserver.assertState(KEYBOARD_ACCESSORY_COLOR, false);

        // Hide the keyboard accessory.
        mBottomAttachedUiObserver.onKeyboardAccessoryVisualStateChanged(
                /* visible= */ false, KEYBOARD_ACCESSORY_COLOR);
        mColorChangeObserver.assertState(null, false);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.MATCH_SIDE_NAVBAR_TO_BROWSER_CONTROLS)
    public void testSideNavbar_MatchesBrowserControlsWhenTopAndBottomVisible() {
        when(mInsetObserver.getLastRawWindowInsets()).thenReturn(LEFT_SIDE_NAV_BAR_INSETS);
        mBottomAttachedUiObserver.onInsetChanged();
        mColorChangeObserver.assertState(
                /* expectedColor= */ null, /* expectedForceShowDivider= */ false);

        // Only top controls visible -> no color emitted.
        mBottomAttachedUiObserver.onTopControlsHeightChanged(
                TOP_CONTROLS_HEIGHT, /* topControlsMinHeight= */ 0);
        mColorChangeObserver.assertState(
                /* expectedColor= */ null, /* expectedForceShowDivider= */ false);

        // Top controls + bottom chin only -> still no color emitted.
        when(mBottomControlsStacker.hasVisibleLayersOtherThan(
                        eq(BottomControlsStacker.LayerType.BOTTOM_CHIN)))
                .thenReturn(false);
        mBottomAttachedUiObserver.onBottomControlsBackgroundColorChanged(BROWSER_CONTROLS_COLOR);
        mBottomAttachedUiObserver.onBottomControlsHeightChanged(
                BOTTOM_CHIN_HEIGHT, /* bottomControlsMinHeight= */ 0);
        mColorChangeObserver.assertState(
                /* expectedColor= */ null, /* expectedForceShowDivider= */ false);

        // Both top and non-bottom-chin bottom controls visible -> matches browser controls color.
        when(mBottomControlsStacker.hasVisibleLayersOtherThan(
                        eq(BottomControlsStacker.LayerType.BOTTOM_CHIN)))
                .thenReturn(true);
        mBottomAttachedUiObserver.onBottomControlsHeightChanged(
                BOTTOM_CONTROLS_HEIGHT, /* bottomControlsMinHeight= */ 0);
        mColorChangeObserver.assertState(
                BROWSER_CONTROLS_COLOR, /* expectedForceShowDivider= */ false);

        // Right-side navbar also matches browser controls color.
        when(mInsetObserver.getLastRawWindowInsets()).thenReturn(SIDE_NAV_BAR_INSETS);
        mBottomAttachedUiObserver.onInsetChanged();
        mColorChangeObserver.assertState(
                BROWSER_CONTROLS_COLOR, /* expectedForceShowDivider= */ false);

        // Scroll both top and bottom controls off screen -> reverts to null with animation.
        mBottomAttachedUiObserver.onControlsOffsetChanged(
                /* topOffset= */ -TOP_CONTROLS_HEIGHT,
                /* topControlsMinHeightOffset= */ 0,
                /* topControlsMinHeightChanged= */ false,
                /* bottomOffset= */ BOTTOM_CONTROLS_HEIGHT,
                /* bottomControlsMinHeightOffset= */ 0,
                /* bottomControlsMinHeightChanged= */ false,
                /* requestNewFrame= */ false,
                /* isVisibilityForced= */ false);
        mColorChangeObserver
                .assertState(/* expectedColor= */ null, /* expectedForceShowDivider= */ false)
                .assertDisabledAnimation(/* expectedDisabledAnimation= */ false);

        // Scroll both bars partway back on screen -> matches browser controls color again.
        mBottomAttachedUiObserver.onControlsOffsetChanged(
                /* topOffset= */ -TOP_CONTROLS_HEIGHT / 2,
                /* topControlsMinHeightOffset= */ 0,
                /* topControlsMinHeightChanged= */ false,
                /* bottomOffset= */ BOTTOM_CONTROLS_HEIGHT / 2,
                /* bottomControlsMinHeightOffset= */ 0,
                /* bottomControlsMinHeightChanged= */ false,
                /* requestNewFrame= */ false,
                /* isVisibilityForced= */ false);
        mColorChangeObserver.assertState(
                BROWSER_CONTROLS_COLOR, /* expectedForceShowDivider= */ false);

        // Scroll only top controls off while bottom controls stay visible -> reverts to null.
        mBottomAttachedUiObserver.onControlsOffsetChanged(
                /* topOffset= */ -TOP_CONTROLS_HEIGHT,
                /* topControlsMinHeightOffset= */ 0,
                /* topControlsMinHeightChanged= */ false,
                /* bottomOffset= */ 0,
                /* bottomControlsMinHeightOffset= */ 0,
                /* bottomControlsMinHeightChanged= */ false,
                /* requestNewFrame= */ false,
                /* isVisibilityForced= */ false);
        mColorChangeObserver.assertState(
                /* expectedColor= */ null, /* expectedForceShowDivider= */ false);

        // Scroll only bottom controls off while top controls stay visible -> stays null.
        mBottomAttachedUiObserver.onControlsOffsetChanged(
                /* topOffset= */ 0,
                /* topControlsMinHeightOffset= */ 0,
                /* topControlsMinHeightChanged= */ false,
                /* bottomOffset= */ BOTTOM_CONTROLS_HEIGHT,
                /* bottomControlsMinHeightOffset= */ 0,
                /* bottomControlsMinHeightChanged= */ false,
                /* requestNewFrame= */ false,
                /* isVisibilityForced= */ false);
        mColorChangeObserver.assertState(
                /* expectedColor= */ null, /* expectedForceShowDivider= */ false);

        // Both visible again, then hide top controls (e.g. bottom omnibox) -> reverts to null.
        mBottomAttachedUiObserver.onControlsOffsetChanged(
                /* topOffset= */ 0,
                /* topControlsMinHeightOffset= */ 0,
                /* topControlsMinHeightChanged= */ false,
                /* bottomOffset= */ 0,
                /* bottomControlsMinHeightOffset= */ 0,
                /* bottomControlsMinHeightChanged= */ false,
                /* requestNewFrame= */ false,
                /* isVisibilityForced= */ false);
        mColorChangeObserver.assertState(
                BROWSER_CONTROLS_COLOR, /* expectedForceShowDivider= */ false);
        mBottomAttachedUiObserver.onTopControlsHeightChanged(
                /* topControlsHeight= */ 0, /* topControlsMinHeight= */ 0);
        mColorChangeObserver.assertState(
                /* expectedColor= */ null, /* expectedForceShowDivider= */ false);
    }

    @Test
    @DisableFeatures(ChromeFeatureList.MATCH_SIDE_NAVBAR_TO_BROWSER_CONTROLS)
    public void testSideNavbar_FeatureDisabled_DoesNotMatchBrowserControls() {
        when(mInsetObserver.getLastRawWindowInsets()).thenReturn(LEFT_SIDE_NAV_BAR_INSETS);
        mBottomAttachedUiObserver.onInsetChanged();

        when(mBottomControlsStacker.hasVisibleLayersOtherThan(
                        eq(BottomControlsStacker.LayerType.BOTTOM_CHIN)))
                .thenReturn(true);
        mBottomAttachedUiObserver.onTopControlsHeightChanged(
                TOP_CONTROLS_HEIGHT, /* topControlsMinHeight= */ 0);
        mBottomAttachedUiObserver.onBottomControlsBackgroundColorChanged(BROWSER_CONTROLS_COLOR);
        mBottomAttachedUiObserver.onBottomControlsHeightChanged(
                BOTTOM_CONTROLS_HEIGHT, /* bottomControlsMinHeight= */ 0);
        mColorChangeObserver.assertState(
                /* expectedColor= */ null, /* expectedForceShowDivider= */ false);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.MATCH_SIDE_NAVBAR_TO_BROWSER_CONTROLS)
    public void testSideNavbar_IgnoresNonBrowserControlBottomUi() {
        when(mInsetObserver.getLastRawWindowInsets()).thenReturn(LEFT_SIDE_NAV_BAR_INSETS);
        mBottomAttachedUiObserver.onInsetChanged();

        mBottomAttachedUiObserver.onKeyboardAccessoryVisualStateChanged(
                /* visible= */ true, KEYBOARD_ACCESSORY_COLOR);
        mColorChangeObserver.assertState(
                /* expectedColor= */ null, /* expectedForceShowDivider= */ false);
    }

    @Test
    public void testAdaptsColorToOmniboxSuggestions() {
        mColorChangeObserver.assertState(null, false);

        mBottomAttachedUiObserver.onOmniboxSuggestionsBackgroundColorChanged(
                OMNIBOX_SUGGESTIONS_COLOR);
        mBottomAttachedUiObserver.onOmniboxSessionStateChange(true);
        mColorChangeObserver.assertState(OMNIBOX_SUGGESTIONS_COLOR, false);

        mBottomAttachedUiObserver.onOmniboxSessionStateChange(false);
        mColorChangeObserver.assertState(null, false);

        mBottomAttachedUiObserver.onOmniboxSuggestionsBackgroundColorChanged(
                OMNIBOX_SUGGESTIONS_COLOR_2);
        mBottomAttachedUiObserver.onOmniboxSessionStateChange(true);
        mColorChangeObserver.assertState(OMNIBOX_SUGGESTIONS_COLOR_2, false);

        mBottomAttachedUiObserver.onOmniboxSessionStateChange(false);
        mColorChangeObserver.assertState(null, false);
    }

    @Test
    public void testSetAccessorySheetVisualStateObserver() {
        verify(mAccessorySheetVisualStateProvider).addObserver(eq(mBottomAttachedUiObserver));

        mAccessorySheetVisualStateSupplier.set(
                org.mockito.Mockito.mock(AccessorySheetVisualStateProvider.class));
        verify(mAccessorySheetVisualStateProvider).removeObserver(eq(mBottomAttachedUiObserver));
    }

    @Test
    public void testAdaptsColorToAccessorySheet() {
        mColorChangeObserver.assertState(null, false);

        mBottomAttachedUiObserver.onAccessorySheetStateChanged(true, ACCESSORY_SHEET_COLOR);
        mColorChangeObserver
                .assertState(ACCESSORY_SHEET_COLOR, false)
                .assertDisabledAnimation(true);

        mBottomAttachedUiObserver.onAccessorySheetStateChanged(false, ACCESSORY_SHEET_COLOR);
        mColorChangeObserver.assertState(null, false);
    }

    @Test
    public void testSetKeyboardAccessoryVisualStateObserver() {
        verify(mKeyboardAccessoryVisualStateProvider).addObserver(eq(mBottomAttachedUiObserver));

        mKeyboardAccessoryVisualStateSupplier.set(
                org.mockito.Mockito.mock(KeyboardAccessoryVisualStateProvider.class));
        verify(mKeyboardAccessoryVisualStateProvider).removeObserver(eq(mBottomAttachedUiObserver));
    }

    @Test
    public void testAdaptsColorToKeyboardAccessory() {
        mColorChangeObserver.assertState(null, false);

        mBottomAttachedUiObserver.onKeyboardAccessoryVisualStateChanged(
                true, KEYBOARD_ACCESSORY_COLOR);
        mColorChangeObserver.assertState(KEYBOARD_ACCESSORY_COLOR, false);

        mBottomAttachedUiObserver.onKeyboardAccessoryVisualStateChanged(
                false, KEYBOARD_ACCESSORY_COLOR);
        mColorChangeObserver.assertState(null, false);
    }

    @Test
    public void testColorPrioritization() {
        mColorChangeObserver.assertState(null, false);

        // Show the keyboard accessory.
        mBottomAttachedUiObserver.onKeyboardAccessoryVisualStateChanged(
                /* visible= */ true, KEYBOARD_ACCESSORY_COLOR);
        mColorChangeObserver.assertState(KEYBOARD_ACCESSORY_COLOR, false);

        // Show bottom controls.
        when(mBottomControlsStacker.hasVisibleLayersOtherThan(
                        eq(BottomControlsStacker.LayerType.BOTTOM_CHIN)))
                .thenReturn(true);
        mBottomAttachedUiObserver.onBottomControlsBackgroundColorChanged(BROWSER_CONTROLS_COLOR);
        mBottomAttachedUiObserver.onBottomControlsHeightChanged(BOTTOM_CONTROLS_HEIGHT, 0);
        mColorChangeObserver.assertState(BROWSER_CONTROLS_COLOR, false);

        // Show overlay panel.
        mBottomAttachedUiObserver.onOverlayPanelStateChanged(
                PanelState.PEEKED, OVERLAY_PANEL_COLOR);
        mColorChangeObserver.assertState(BROWSER_CONTROLS_COLOR, false);

        // Show bottom sheet.
        doReturn(BOTTOM_SHEET_YELLOW).when(mBottomSheetController).getSheetBackgroundColor();
        mBottomAttachedUiObserver.onSheetContentChanged(mSheetContent);
        openBottomSheet();
        mColorChangeObserver.assertState(BOTTOM_SHEET_YELLOW, false);

        // Show omnibox suggestions.
        mBottomAttachedUiObserver.onOmniboxSessionStateChange(true);
        mBottomAttachedUiObserver.onOmniboxSuggestionsBackgroundColorChanged(
                OMNIBOX_SUGGESTIONS_COLOR);
        mColorChangeObserver.assertState(OMNIBOX_SUGGESTIONS_COLOR, false);

        // Show accessory sheet.
        mBottomAttachedUiObserver.onAccessorySheetStateChanged(true, ACCESSORY_SHEET_COLOR);
        mColorChangeObserver
                .assertState(ACCESSORY_SHEET_COLOR, false)
                .assertDisabledAnimation(true);

        // Hide accessory sheet.
        mBottomAttachedUiObserver.onAccessorySheetStateChanged(false, ACCESSORY_SHEET_COLOR);
        mColorChangeObserver.assertState(OMNIBOX_SUGGESTIONS_COLOR, false);

        // Hide omnibox suggestions.
        mBottomAttachedUiObserver.onOmniboxSessionStateChange(false);
        mColorChangeObserver.assertState(BOTTOM_SHEET_YELLOW, false);

        // Hide bottom sheet.
        dismissBottomSheet();
        mColorChangeObserver.assertState(BROWSER_CONTROLS_COLOR, false);

        // Hide overlay panel.
        mBottomAttachedUiObserver.onOverlayPanelStateChanged(
                PanelState.CLOSED, OVERLAY_PANEL_COLOR);
        mColorChangeObserver.assertState(BROWSER_CONTROLS_COLOR, false);

        // Hide bottom controls.
        when(mBottomControlsStacker.hasVisibleLayersOtherThan(
                        eq(BottomControlsStacker.LayerType.BOTTOM_CHIN)))
                .thenReturn(false);
        mBottomAttachedUiObserver.onBottomControlsHeightChanged(0, 0);
        mColorChangeObserver.assertState(KEYBOARD_ACCESSORY_COLOR, false);
    }

    @Test
    public void testColorPrioritization_bottomToolbar() {
        when(mOverlayPanelStateProvider.isFullWidthSizePanel()).thenReturn(true);
        doReturn(ControlsPosition.BOTTOM).when(mBrowserControlsStateProvider).getControlsPosition();
        doReturn(0.0f).when(mBrowserControlsStateProvider).getBrowserControlHiddenRatio();

        when(mBottomControlsStacker.hasVisibleLayersOtherThan(
                        eq(BottomControlsStacker.LayerType.BOTTOM_CHIN)))
                .thenReturn(true);
        when(mBottomControlsStacker.hasVisibleLayersOtherThan(
                        eq(
                                Set.of(
                                        BottomControlsStacker.LayerType.BOTTOM_CHIN,
                                        BottomControlsStacker.LayerType.BOTTOM_SHEET))))
                .thenReturn(true);
        mBottomAttachedUiObserver.onBottomControlsBackgroundColorChanged(BROWSER_CONTROLS_COLOR);
        mBottomAttachedUiObserver.onBottomControlsHeightChanged(BOTTOM_CONTROLS_HEIGHT, 0);
        mColorChangeObserver.assertState(BROWSER_CONTROLS_COLOR, false);

        mBottomAttachedUiObserver.onOverlayPanelStateChanged(
                PanelState.PEEKED, OVERLAY_PANEL_COLOR);
        mColorChangeObserver.assertState(BROWSER_CONTROLS_COLOR, false);

        mBottomAttachedUiObserver.onOverlayPanelStateChanged(
                PanelState.EXPANDED, OVERLAY_PANEL_COLOR);
        mColorChangeObserver.assertState(null, false);

        mBottomAttachedUiObserver.onOverlayPanelStateChanged(
                PanelState.PEEKED, OVERLAY_PANEL_COLOR);

        doReturn(BOTTOM_SHEET_YELLOW).when(mBottomSheetController).getSheetBackgroundColor();
        mBottomAttachedUiObserver.onSheetContentChanged(mSheetContent);
        peekBottomSheet();
        mColorChangeObserver.assertState(BROWSER_CONTROLS_COLOR, false);

        doReturn(1.0f).when(mBrowserControlsStateProvider).getBrowserControlHiddenRatio();
        mBottomAttachedUiObserver.onControlsOffsetChanged(
                0, 0, false, BOTTOM_CONTROLS_HEIGHT, 0, false, false, false);

        doReturn(BOTTOM_SHEET_YELLOW).when(mBottomSheetController).getSheetBackgroundColor();
        mBottomAttachedUiObserver.onSheetContentChanged(mSheetContent);
        openBottomSheet();
        mColorChangeObserver.assertState(BOTTOM_SHEET_YELLOW, false);

        doReturn(0.0f).when(mBrowserControlsStateProvider).getBrowserControlHiddenRatio();
        doReturn(ControlsPosition.TOP).when(mBrowserControlsStateProvider).getControlsPosition();
        mBottomAttachedUiObserver.onControlsOffsetChanged(0, 0, false, 0, 0, false, false, false);

        dismissBottomSheet();
        mColorChangeObserver.assertState(BROWSER_CONTROLS_COLOR, false);

        mBottomAttachedUiObserver.onOverlayPanelStateChanged(
                PanelState.CLOSED, OVERLAY_PANEL_COLOR);
        mColorChangeObserver.assertState(BROWSER_CONTROLS_COLOR, false);
    }

    @Test
    @DisableFeatures(ChromeFeatureList.ANDROID_BOTTOM_BAR)
    public void testNavBarColorAnimationsOverlayPanel() {
        mBottomAttachedUiObserver.onOverlayPanelStateChanged(
                PanelState.CLOSED, OVERLAY_PANEL_COLOR);
        mColorChangeObserver.assertState(null, false);

        // Nav bar color animations disabled on appearance.
        mBottomAttachedUiObserver.onOverlayPanelStateChanged(
                PanelState.PEEKED, OVERLAY_PANEL_COLOR);
        mColorChangeObserver.assertState(OVERLAY_PANEL_COLOR, false).assertDisabledAnimation(true);

        mBottomAttachedUiObserver.onOverlayPanelStateChanged(
                PanelState.EXPANDED, OVERLAY_PANEL_COLOR);
        mColorChangeObserver.assertState(null, false).assertDisabledAnimation(true);

        mBottomAttachedUiObserver.onOverlayPanelStateChanged(
                PanelState.MAXIMIZED, OVERLAY_PANEL_COLOR);
        mColorChangeObserver.assertState(null, false).assertDisabledAnimation(true);

        mBottomAttachedUiObserver.onOverlayPanelStateChanged(
                PanelState.PEEKED, OVERLAY_PANEL_COLOR);
        mColorChangeObserver.assertState(OVERLAY_PANEL_COLOR, false).assertDisabledAnimation(true);

        // Nav bar color animations enabled on disappearance.
        mBottomAttachedUiObserver.onOverlayPanelStateChanged(
                PanelState.CLOSED, OVERLAY_PANEL_COLOR);
        mColorChangeObserver.assertState(null, false);
    }

    @Test
    @DisableFeatures(ChromeFeatureList.ANDROID_BOTTOM_BAR)
    public void testNavBarColorAnimationsBottomSheet() {
        mBottomAttachedUiObserver.onSheetContentChanged(mSheetContent);
        mColorChangeObserver.assertState(null, false);

        openBottomSheet();
        mColorChangeObserver.assertState(null, false);
        dismissBottomSheet();
        mColorChangeObserver.assertState(null, false);

        doReturn(BOTTOM_SHEET_CYAN).when(mBottomSheetController).getSheetBackgroundColor();
        mBottomAttachedUiObserver.onSheetContentChanged(mSheetContent);
        openBottomSheet();
        // Nav bar color animations disabled on appearance.
        mColorChangeObserver.assertState(BOTTOM_SHEET_CYAN, false).assertDisabledAnimation(true);

        dismissBottomSheet();
        // Nav bar color animations enabled on disappearance.
        mColorChangeObserver.assertState(null, false);
    }

    @Test
    @DisableFeatures(ChromeFeatureList.ANDROID_BOTTOM_BAR)
    public void testNavBarColorAnimationsBrowserControls() {
        mColorChangeObserver.assertState(null, false);
        when(mBottomControlsStacker.hasVisibleLayersOtherThan(
                        eq(BottomControlsStacker.LayerType.BOTTOM_CHIN)))
                .thenReturn(true);

        // Show bottom controls.
        mBottomAttachedUiObserver.onBottomControlsBackgroundColorChanged(BROWSER_CONTROLS_COLOR);
        mBottomAttachedUiObserver.onBottomControlsHeightChanged(BOTTOM_CONTROLS_HEIGHT, 0);
        // Nav bar color animations disabled on appearance.
        mColorChangeObserver
                .assertState(BROWSER_CONTROLS_COLOR, false)
                .assertDisabledAnimation(true);

        // Scroll off bottom controls partway.
        mBottomAttachedUiObserver.onControlsOffsetChanged(
                0, 0, false, BOTTOM_CONTROLS_HEIGHT / 2, 0, false, false, false);
        mColorChangeObserver
                .assertState(BROWSER_CONTROLS_COLOR, false)
                .assertDisabledAnimation(true);

        // Scroll off bottom controls fully.
        mBottomAttachedUiObserver.onControlsOffsetChanged(
                0, 0, false, BOTTOM_CONTROLS_HEIGHT, 0, false, false, false);
        // Nav bar color animations enabled when scrolling off.
        mColorChangeObserver.assertState(null, false);

        // Scroll bottom controls back.
        mBottomAttachedUiObserver.onControlsOffsetChanged(0, 0, false, 0, 0, false, false, false);
        // Nav bar color animations enabled when scrolling on.
        mColorChangeObserver.assertState(BROWSER_CONTROLS_COLOR, false);

        // Hide bottom controls.
        when(mBottomControlsStacker.hasVisibleLayersOtherThan(
                        eq(BottomControlsStacker.LayerType.BOTTOM_CHIN)))
                .thenReturn(false);
        mBottomAttachedUiObserver.onBottomControlsHeightChanged(0, 0);
        // Nav bar color animations enabled on disappearance.
        mColorChangeObserver.assertState(null, false);
    }

    @Test
    public void testNavBarColorAnimationsBottomToolbar() {
        doReturn(ControlsPosition.BOTTOM).when(mBrowserControlsStateProvider).getControlsPosition();
        doReturn(0.0f).when(mBrowserControlsStateProvider).getBrowserControlHiddenRatio();

        when(mBottomControlsStacker.hasVisibleLayersOtherThan(
                        eq(BottomControlsStacker.LayerType.BOTTOM_CHIN)))
                .thenReturn(true);
        mBottomAttachedUiObserver.onBottomControlsBackgroundColorChanged(BROWSER_CONTROLS_COLOR);
        mBottomAttachedUiObserver.onBottomControlsHeightChanged(BOTTOM_CONTROLS_HEIGHT, 0);

        // Nav bar color animations disabled when the bottom toolbar is visible.
        mColorChangeObserver
                .assertState(BROWSER_CONTROLS_COLOR, false)
                .assertDisabledAnimation(true);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.BOTTOM_CONTROLS_JANK_IMPROVEMENT)
    public void testNavBarColorAnimationsBottomToolbar_DisabledWhenOffScreenWithJankImprovement() {
        doReturn(ControlsPosition.BOTTOM).when(mBrowserControlsStateProvider).getControlsPosition();
        doReturn(0.0f).when(mBrowserControlsStateProvider).getBottomControlHiddenRatio();

        when(mBottomControlsStacker.hasVisibleLayersOtherThan(
                        eq(BottomControlsStacker.LayerType.BOTTOM_CHIN)))
                .thenReturn(true);
        mBottomAttachedUiObserver.onBottomControlsBackgroundColorChanged(BROWSER_CONTROLS_COLOR);
        mBottomAttachedUiObserver.onBottomControlsHeightChanged(
                BOTTOM_CONTROLS_HEIGHT, /* bottomControlsMinHeight= */ 0);
        mColorChangeObserver
                .assertState(BROWSER_CONTROLS_COLOR, /* expectedForceShowDivider= */ false)
                .assertDisabledAnimation(true);

        // Scroll off bottom controls completely: hidden ratio becomes 1.0f.
        // With sBottomControlsJankImprovement enabled, animation should still be disabled.
        doReturn(1.0f).when(mBrowserControlsStateProvider).getBottomControlHiddenRatio();
        mBottomAttachedUiObserver.onControlsOffsetChanged(
                /* topOffset= */ 0,
                /* topControlsMinHeightOffset= */ 0,
                /* topControlsMinHeightChanged= */ false,
                BOTTOM_CONTROLS_HEIGHT,
                /* bottomControlsMinHeightOffset= */ 0,
                /* bottomControlsMinHeightChanged= */ false,
                /* requestNewFrame= */ false,
                /* isVisibilityForced= */ false);
        mColorChangeObserver
                .assertState(/* expectedColor= */ null, /* expectedForceShowDivider= */ false)
                .assertDisabledAnimation(true);

        // Subsequent color update while still off-screen: animation should no longer be disabled.
        mBottomAttachedUiObserver.onOmniboxSuggestionsBackgroundColorChanged(
                OMNIBOX_SUGGESTIONS_COLOR);
        mBottomAttachedUiObserver.onOmniboxSessionStateChange(true);
        mColorChangeObserver
                .assertState(OMNIBOX_SUGGESTIONS_COLOR, /* expectedForceShowDivider= */ false)
                .assertDisabledAnimation(false);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.BOTTOM_SHEET_AS_BROWSER_CONTROLS)
    public void testAdaptsColorToBottomSheet_actsAsBrowserControls() {
        doReturn(true)
                .when(mBottomControlsStacker)
                .hasVisibleLayersOtherThan(eq(BottomControlsStacker.LayerType.BOTTOM_CHIN));
        doReturn(true).when(mSheetContent).actsAsBrowserControls();
        doReturn(mSheetContent).when(mBottomSheetController).getCurrentSheetContent();
        doReturn(BOTTOM_SHEET_YELLOW).when(mBottomSheetController).getSheetBackgroundColor();

        mBottomAttachedUiObserver.onBottomControlsBackgroundColorChanged(BROWSER_CONTROLS_COLOR);
        mBottomAttachedUiObserver.onBottomControlsHeightChanged(BOTTOM_CONTROLS_HEIGHT, 0);
        mBottomAttachedUiObserver.onSheetContentChanged(mSheetContent);
        peekBottomSheet();
        mColorChangeObserver.assertState(BROWSER_CONTROLS_COLOR, false);

        openBottomSheet();
        mColorChangeObserver.assertState(BROWSER_CONTROLS_COLOR, false);
    }

    @Test
    public void testDestroy() {
        mBottomAttachedUiObserver.destroy();
        verify(mOmniboxSuggestionsVisualState).setOmniboxSuggestionsVisualStateObserver(eq(null));
        verify(mAccessorySheetVisualStateProvider).removeObserver(eq(mBottomAttachedUiObserver));
        verify(mBottomSheetController).removeObserver(eq(mBottomAttachedUiObserver));
        verify(mOverlayPanelStateProvider).removeObserver(eq(mBottomAttachedUiObserver));
        verify(mBrowserControlsStateProvider).removeObserver(eq(mBottomAttachedUiObserver));
        verify(mInsetObserver).removeObserver(eq(mBottomAttachedUiObserver));
    }

    private void openBottomSheet() {
        doReturn(SheetState.FULL).when(mBottomSheetController).getSheetState();
        when(mBottomSheetController.isAnchoredToBottomControls()).thenReturn(false);

        mBottomAttachedUiObserver.onSheetStateChanged(SheetState.FULL, 0);
    }

    private void peekBottomSheet() {
        doReturn(SheetState.PEEK).when(mBottomSheetController).getSheetState();
        when(mBottomSheetController.isAnchoredToBottomControls()).thenReturn(true);

        mBottomAttachedUiObserver.onSheetStateChanged(SheetState.PEEK, 0);
    }

    private void dismissBottomSheet() {
        doReturn(SheetState.HIDDEN).when(mBottomSheetController).getSheetState();
        when(mBottomSheetController.isAnchoredToBottomControls()).thenReturn(false);

        mBottomAttachedUiObserver.onSheetStateChanged(SheetState.HIDDEN, 0);
    }

    private static class TestBottomUiObserver implements BottomAttachedUiObserver.Observer {
        private @Nullable @ColorInt Integer mColor;
        private boolean mForceShowDivider;
        private boolean mDisabledAnimation;

        @Override
        public void onBottomAttachedColorChanged(
                @Nullable Integer color, boolean forceShowDivider, boolean disableAnimation) {
            mColor = color;
            mForceShowDivider = forceShowDivider;
            mDisabledAnimation = disableAnimation;
        }

        private TestBottomUiObserver assertState(
                @Nullable @ColorInt Integer expectedColor, boolean expectedForceShowDivider) {
            return assertColor(expectedColor).assertForceShowDivider(expectedForceShowDivider);
        }

        private TestBottomUiObserver assertColor(@Nullable @ColorInt Integer expectedColor) {
            assertEquals("Incorrect bottom attached color.", expectedColor, mColor);
            return this;
        }

        private TestBottomUiObserver assertForceShowDivider(boolean expectedForceShowDivider) {
            assertEquals(
                    "Incorrect value for forceShowDivider.",
                    expectedForceShowDivider,
                    mForceShowDivider);
            return this;
        }

        private TestBottomUiObserver assertDisabledAnimation(boolean expectedDisabledAnimation) {
            assertEquals(
                    "Incorrect value for disabledAnimation.",
                    expectedDisabledAnimation,
                    mDisabledAnimation);
            return this;
        }
    }
}
