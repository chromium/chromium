// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.ui.web_content_hairline;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotEquals;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertSame;
import static org.junit.Assert.assertTrue;

import android.content.pm.ApplicationInfo;
import android.content.res.Configuration;
import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.Rect;
import android.graphics.RectF;
import android.os.Looper;
import android.view.View;

import androidx.annotation.ColorInt;

import org.junit.Before;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.robolectric.Robolectric;
import org.robolectric.Shadows;
import org.robolectric.annotation.Config;
import org.robolectric.annotation.GraphicsMode;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.chrome.browser.ui.web_content_hairline.WebContentPaneFrameSpec.OutlineStyle;
import org.chromium.components.browser_ui.styles.IncognitoColors;
import org.chromium.components.browser_ui.styles.SemanticColorUtils;
import org.chromium.ui.base.TestActivity;

/** Unit tests for {@link WebContentPaneFrameView}. */
@RunWith(BaseRobolectricTestRunner.class)
@GraphicsMode(GraphicsMode.Mode.NATIVE)
public class WebContentPaneFrameViewTest {
    private static final float EPSILON = 0.001f;

    private TestActivity mActivity;
    private WebContentPaneFrameView mView;

    @Before
    public void setUp() {
        mActivity = Robolectric.buildActivity(TestActivity.class).setup().get();
        mActivity.setTheme(R.style.Theme_BrowserUI_DayNight);
        mView = new WebContentPaneFrameView(mActivity);
    }

    @Test
    public void testDayThemeColorsAndOutlineStyles() {
        assertNonIncognitoThemeColors();
    }

    @Test
    @Config(qualifiers = "night")
    public void testNightThemeColorsAndOutlineStyles() {
        assertNonIncognitoThemeColors();
    }

    @Test
    public void testIncognitoColorsAndVtRailToken() {
        mView.setIncognitoState(/* isIncognito= */ true);

        int expectedSurface = mActivity.getColor(R.color.default_bg_color_dark);
        int expectedVtRail = mActivity.getColor(R.color.tab_strip_tablet_bg_incognito);
        assertNotEquals(
                "Incognito VT rail color must be distinct from default_bg_color_dark.",
                expectedSurface,
                expectedVtRail);
        assertEquals(expectedSurface, mView.getSurfaceMaskColorForTesting());
        assertEquals(expectedVtRail, mView.getRailMaskColorForTesting());

        int incognitoDivider = mActivity.getColor(R.color.divider_color_light);
        assertOutlineStyleColors(
                incognitoDivider,
                mActivity.getColor(R.color.hairline_stroke_color_light),
                incognitoDivider,
                IncognitoColors.getColorPrimary(mActivity, /* isIncognito= */ true));

        // Switching back to non-Incognito restores adaptive colors.
        mView.setIncognitoState(/* isIncognito= */ false);
        assertEquals(
                SemanticColorUtils.getDefaultBgColor(mActivity),
                mView.getSurfaceMaskColorForTesting());
        assertEquals(
                SemanticColorUtils.getColorSurfaceContainerHighest(mActivity),
                mView.getRailMaskColorForTesting());
        assertEquals(
                SemanticColorUtils.getColorPrimary(mActivity), mView.getStrokeColorForTesting());
    }

    @Test
    public void testOnConfigurationChangedRefreshesColorsAndStrokeWidth() {
        int overrideBg = Color.MAGENTA;
        SemanticColorUtils.setDefaultBgColorForTesting(overrideBg);
        float initialStrokeWidth = mView.getStrokeWidthForTesting();

        Configuration config = new Configuration(mActivity.getResources().getConfiguration());
        config.densityDpi = mActivity.getResources().getConfiguration().densityDpi * 2;
        mActivity.getResources().updateConfiguration(config, /* metrics= */ null);
        mView.onConfigurationChanged(config);

        assertEquals(overrideBg, mView.getSurfaceMaskColorForTesting());
        assertTrue(
                "Stroke width should rescale on density configuration changes.",
                mView.getStrokeWidthForTesting() > initialStrokeWidth);
    }

    @Test
    public void testApplySpecNoOpWhenEqual() {
        mView.applySpec(/* spec= */ null);
        assertNull(mView.getSpecForTesting());

        WebContentPaneFrameSpec spec1 = splitSpec(200, 8f, OutlineStyle.SPLIT_ACTIVE);
        WebContentPaneFrameSpec spec2 = splitSpec(200, 8f, OutlineStyle.SPLIT_ACTIVE);
        mView.applySpec(spec1);
        assertSame(spec1, mView.getSpecForTesting());

        // Equal but distinct spec instance is a no-op and preserves the existing reference.
        mView.applySpec(spec2);
        assertSame(spec1, mView.getSpecForTesting());

        // Changing style triggers an update.
        WebContentPaneFrameSpec spec3 = splitSpec(200, 8f, OutlineStyle.SPLIT_HIGHLIGHTED);
        mView.applySpec(spec3);
        assertSame(spec3, mView.getSpecForTesting());
    }

    @Test
    public void testExteriorCornerMasksDrawRailAndSurfaceTokens() {
        mView.setIncognitoState(/* isIncognito= */ true);
        mView.applySpec(
                WebContentPaneFrameSpec.forSinglePane(
                        /* drawTopEdge= */ false,
                        /* drawLeftEdge= */ false,
                        /* drawRightEdge= */ false,
                        /* topLeftRadiusPx= */ 8f,
                        /* topRightRadiusPx= */ 0f,
                        /* bottomLeftRadiusPx= */ 16f,
                        /* useRailSurfaceForBottomLeft= */ true));

        Bitmap bitmap = renderView(mView, /* width= */ 64, /* height= */ 64);

        assertEquals(mActivity.getColor(R.color.default_bg_color_dark), bitmap.getPixel(0, 0));
        assertEquals(
                mActivity.getColor(R.color.tab_strip_tablet_bg_incognito), bitmap.getPixel(0, 63));
        assertEquals(Color.TRANSPARENT, bitmap.getPixel(32, 32));
        assertEquals(Color.TRANSPARENT, bitmap.getPixel(63, 0));
        assertEquals(Color.TRANSPARENT, bitmap.getPixel(63, 63));
        assertTrue(
                "VT bottom-left corner must not add a stroke path.",
                mView.getStrokePathForTesting().isEmpty());

        // Even if the left edge is drawn alongside a VT rail corner, the stroke stops above the
        // rail corner mask and omits the bottom-left corner arc.
        mView.applySpec(
                WebContentPaneFrameSpec.forSinglePane(
                        /* drawTopEdge= */ false,
                        /* drawLeftEdge= */ true,
                        /* drawRightEdge= */ false,
                        /* topLeftRadiusPx= */ 0f,
                        /* topRightRadiusPx= */ 0f,
                        /* bottomLeftRadiusPx= */ 16f,
                        /* useRailSurfaceForBottomLeft= */ true));
        renderView(mView, /* width= */ 64, /* height= */ 64);
        RectF strokeBounds = new RectF();
        mView.getStrokePathForTesting().computeBounds(strokeBounds, /* exact= */ true);
        float halfStroke = mView.getStrokeWidthForTesting() / 2f;
        assertEquals(halfStroke, strokeBounds.right, EPSILON);
        assertEquals(48f, strokeBounds.bottom, EPSILON);
    }

    @Test
    public void testRtlSafeCornerMaskSuppression() {
        int surfaceColor = SemanticColorUtils.getDefaultBgColor(mActivity);
        // Views resolve to RTL only when the application declares RTL support.
        mActivity.getApplicationInfo().flags |= ApplicationInfo.FLAG_SUPPORTS_RTL;
        mActivity.setContentView(mView);

        // LTR: suppressing bottom-end skips bottom-right and keeps bottom-left.
        Bitmap ltrBitmap = renderSuppressedBottomEndMasks(View.LAYOUT_DIRECTION_LTR);
        assertEquals(surfaceColor, ltrBitmap.getPixel(0, 63));
        assertEquals(Color.TRANSPARENT, ltrBitmap.getPixel(63, 63));

        // RTL: suppressing bottom-end skips bottom-left and keeps bottom-right.
        Bitmap rtlBitmap = renderSuppressedBottomEndMasks(View.LAYOUT_DIRECTION_RTL);
        assertEquals(Color.TRANSPARENT, rtlBitmap.getPixel(0, 63));
        assertEquals(surfaceColor, rtlBitmap.getPixel(63, 63));
    }

    @Test
    public void testSplitPaneDrawAllEdgesAndHighlightedWidth() {
        mView.applySpec(splitSpec(64, 8f, OutlineStyle.SPLIT_ACTIVE));
        Bitmap activeBitmap = renderView(mView, /* width= */ 64, /* height= */ 64);

        // Midpoints of all 4 edges have 1dp inset stroke; 2px inward is transparent.
        int activeStroke = SemanticColorUtils.getColorOutline(mActivity);
        assertEquals(activeStroke, activeBitmap.getPixel(32, 0));
        assertEquals(Color.TRANSPARENT, activeBitmap.getPixel(32, 2));
        assertEquals(activeStroke, activeBitmap.getPixel(32, 63));
        assertEquals(activeStroke, activeBitmap.getPixel(0, 32));
        assertEquals(activeStroke, activeBitmap.getPixel(63, 32));

        // Highlighted style paints a 3dp inset stroke (pixels 0..2 on top edge) and rounded arcs.
        mView.applySpec(splitSpec(64, 8f, OutlineStyle.SPLIT_HIGHLIGHTED));
        Bitmap highlightedBitmap = renderView(mView, /* width= */ 64, /* height= */ 64);
        int highlightedStroke = SemanticColorUtils.getColorPrimary(mActivity);
        assertEquals(highlightedStroke, highlightedBitmap.getPixel(32, 0));
        assertEquals(highlightedStroke, highlightedBitmap.getPixel(32, 2));
        assertEquals(Color.TRANSPARENT, highlightedBitmap.getPixel(32, 4));
        // Pixel (3, 3) lies inside the 3dp top-left arc band [5.0, 8.0] from center (8, 8).
        assertEquals(highlightedStroke, highlightedBitmap.getPixel(3, 3));

        RectF bounds = new RectF();
        mView.getStrokePathForTesting().computeBounds(bounds, /* exact= */ true);
        float halfHighlighted = mView.getStrokeWidthForTesting() / 2f;
        assertEquals(halfHighlighted, bounds.left, EPSILON);
        assertEquals(halfHighlighted, bounds.top, EPSILON);
        assertEquals(64f - halfHighlighted, bounds.right, EPSILON);
        assertEquals(64f - halfHighlighted, bounds.bottom, EPSILON);
    }

    @Test
    public void testPartialEdgePaths() {
        int dividerColor = SemanticColorUtils.getDividerColor(mActivity);

        // Left + top single-pane Side Panel.
        mView.applySpec(
                WebContentPaneFrameSpec.forSinglePane(
                        /* drawTopEdge= */ true,
                        /* drawLeftEdge= */ true,
                        /* drawRightEdge= */ false,
                        /* topLeftRadiusPx= */ 8f,
                        /* topRightRadiusPx= */ 0f,
                        /* bottomLeftRadiusPx= */ 0f,
                        /* useRailSurfaceForBottomLeft= */ false));
        Bitmap leftTopBitmap = renderView(mView, /* width= */ 64, /* height= */ 64);
        assertEquals(dividerColor, leftTopBitmap.getPixel(32, 0));
        assertEquals(dividerColor, leftTopBitmap.getPixel(0, 32));
        assertEquals(Color.TRANSPARENT, leftTopBitmap.getPixel(63, 32));
        assertEquals(Color.TRANSPARENT, leftTopBitmap.getPixel(32, 63));

        // Right-only Side Panel with top hairline hidden (starts subpath at top-right arc).
        mView.applySpec(
                WebContentPaneFrameSpec.forSinglePane(
                        /* drawTopEdge= */ false,
                        /* drawLeftEdge= */ false,
                        /* drawRightEdge= */ true,
                        /* topLeftRadiusPx= */ 0f,
                        /* topRightRadiusPx= */ 8f,
                        /* bottomLeftRadiusPx= */ 0f,
                        /* useRailSurfaceForBottomLeft= */ false));
        Bitmap rightOnlyBitmap = renderView(mView, /* width= */ 64, /* height= */ 64);
        RectF rightOnlyBounds = new RectF();
        mView.getStrokePathForTesting().computeBounds(rightOnlyBounds, /* exact= */ true);
        assertEquals(mView.getStrokeWidthForTesting() / 2f, rightOnlyBounds.top, EPSILON);
        assertEquals(dividerColor, rightOnlyBitmap.getPixel(63, 32));
        assertEquals(Color.TRANSPARENT, rightOnlyBitmap.getPixel(0, 32));
        assertEquals(Color.TRANSPARENT, rightOnlyBitmap.getPixel(32, 0));
    }

    @Test
    public void testSmallEmptyAndClearedSpecBounds() {
        mView.applySpec(splitSpec(4, 16f, OutlineStyle.SPLIT_HIGHLIGHTED));
        renderView(mView, /* width= */ 4, /* height= */ 4);
        assertFalse(mView.getStrokePathForTesting().isEmpty());
        RectF bounds = new RectF();
        mView.getStrokePathForTesting().computeBounds(bounds, /* exact= */ true);
        assertTrue(bounds.left >= 0f && bounds.top >= 0f);
        assertTrue(bounds.right <= 4f && bounds.bottom <= 4f);

        // Width smaller than 3dp stroke omits the stroke cleanly.
        renderView(mView, /* width= */ 2, /* height= */ 2);
        assertTrue(mView.getStrokePathForTesting().isEmpty());

        // Clearing spec rewinds a previously non-empty stroke path cleanly.
        renderView(mView, /* width= */ 64, /* height= */ 64);
        assertFalse(mView.getStrokePathForTesting().isEmpty());
        mView.applySpec(/* spec= */ null);
        renderView(mView, /* width= */ 64, /* height= */ 64);
        assertTrue(mView.getStrokePathForTesting().isEmpty());
    }

    private void assertNonIncognitoThemeColors() {
        assertEquals(
                SemanticColorUtils.getDefaultBgColor(mActivity),
                mView.getSurfaceMaskColorForTesting());
        assertEquals(
                SemanticColorUtils.getColorSurfaceContainerHighest(mActivity),
                mView.getRailMaskColorForTesting());
        assertOutlineStyleColors(
                SemanticColorUtils.getDividerColor(mActivity),
                SemanticColorUtils.getColorOutline(mActivity),
                SemanticColorUtils.getColorOutlineVariant(mActivity),
                SemanticColorUtils.getColorPrimary(mActivity));
    }

    private void assertOutlineStyleColors(
            @ColorInt int defaultColor,
            @ColorInt int activeColor,
            @ColorInt int inactiveColor,
            @ColorInt int highlightedColor) {
        float normalWidth =
                mActivity.getResources().getDimension(R.dimen.web_content_pane_outline_width);
        float highlightedWidth =
                mActivity
                        .getResources()
                        .getDimension(R.dimen.web_content_pane_highlighted_outline_width);

        assertStrokeStyle(splitSpec(100, 8f, OutlineStyle.DEFAULT), defaultColor, normalWidth);
        assertStrokeStyle(splitSpec(100, 8f, OutlineStyle.SPLIT_ACTIVE), activeColor, normalWidth);
        assertStrokeStyle(
                splitSpec(100, 8f, OutlineStyle.SPLIT_INACTIVE), inactiveColor, normalWidth);
        assertStrokeStyle(
                splitSpec(100, 8f, OutlineStyle.SPLIT_HIGHLIGHTED),
                highlightedColor,
                highlightedWidth);
    }

    private void assertStrokeStyle(
            WebContentPaneFrameSpec spec, @ColorInt int expectedColor, float expectedWidth) {
        mView.applySpec(spec);
        assertEquals(expectedColor, mView.getStrokeColorForTesting());
        assertEquals(expectedWidth, mView.getStrokeWidthForTesting(), EPSILON);
    }

    private static WebContentPaneFrameSpec splitSpec(
            int size, float cornerRadiusPx, @OutlineStyle int style) {
        return WebContentPaneFrameSpec.forSplitPane(
                new Rect(0, 0, size, size), cornerRadiusPx, style);
    }

    private Bitmap renderSuppressedBottomEndMasks(int layoutDirection) {
        mView.setLayoutDirection(layoutDirection);
        Shadows.shadowOf(Looper.getMainLooper()).idle();
        assertEquals(layoutDirection, mView.getLayoutDirection());
        Bitmap bitmap = Bitmap.createBitmap(64, 64, Bitmap.Config.ARGB_8888);
        mView.drawExteriorCornerMasks(
                new Canvas(bitmap),
                /* width= */ 64f,
                /* height= */ 64f,
                /* topLeftRadius= */ 8f,
                /* topRightRadius= */ 8f,
                /* bottomLeftRadius= */ 8f,
                /* bottomRightRadius= */ 8f,
                /* useRailSurfaceForBottomLeft= */ false,
                /* suppressBottomEndCorner= */ true);
        return bitmap;
    }

    private static Bitmap renderView(WebContentPaneFrameView view, int width, int height) {
        view.measure(
                View.MeasureSpec.makeMeasureSpec(width, View.MeasureSpec.EXACTLY),
                View.MeasureSpec.makeMeasureSpec(height, View.MeasureSpec.EXACTLY));
        view.layout(0, 0, width, height);
        Bitmap bitmap = Bitmap.createBitmap(width, height, Bitmap.Config.ARGB_8888);
        view.draw(new Canvas(bitmap));
        return bitmap;
    }
}
