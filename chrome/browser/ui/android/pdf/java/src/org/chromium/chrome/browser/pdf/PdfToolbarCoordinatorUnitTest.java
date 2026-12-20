// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.pdf;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.anyFloat;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import android.app.Activity;
import android.os.Build;
import android.view.KeyEvent;
import android.view.LayoutInflater;
import android.view.View;
import android.view.ViewGroup;
import android.view.ViewGroup.MarginLayoutParams;
import android.view.inputmethod.EditorInfo;
import android.widget.EditText;
import android.widget.ImageView;
import android.widget.ListView;
import android.widget.TextView;

import androidx.annotation.IdRes;
import androidx.annotation.StringRes;
import androidx.constraintlayout.widget.ConstraintLayout;
import androidx.core.view.AccessibilityDelegateCompat;
import androidx.core.view.ViewCompat;
import androidx.core.view.accessibility.AccessibilityNodeInfoCompat;
import androidx.test.ext.junit.rules.ActivityScenarioRule;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.AdditionalMatchers;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.annotation.Config;
import org.robolectric.annotation.GraphicsMode;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.pdf.PdfUtils.PdfToolbarAction;
import org.chromium.ui.base.TestActivity;
import org.chromium.ui.hierarchicalmenu.HierarchicalMenuController;
import org.chromium.ui.listmenu.ListMenu;
import org.chromium.ui.listmenu.ListMenuButton;
import org.chromium.ui.listmenu.ListMenuItemProperties;
import org.chromium.ui.listmenu.ListMenuSubmenuItemProperties;
import org.chromium.ui.modelutil.MVCListAdapter.ListItem;

@RunWith(BaseRobolectricTestRunner.class)
@EnableFeatures({ChromeFeatureList.INLINE_PDF_V2})
@Config(sdk = Build.VERSION_CODES.VANILLA_ICE_CREAM)
public class PdfToolbarCoordinatorUnitTest {
    private static final String TITLE = "test_title.pdf";
    private static final int PAGE_COUNT = 100;
    private static final String INITIAL_PAGE_NUMBER = "50";

    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Rule
    public ActivityScenarioRule<TestActivity> mActivityScenarioRule =
            new ActivityScenarioRule<>(TestActivity.class);

    @Mock private PdfToolbarActionsDelegate mDelegate;

    private Activity mActivity;
    private View mPdfPageView;
    private PdfToolbarCoordinator mPdfToolbarCoordinator;

    @Before
    public void setUp() {
        mActivityScenarioRule.getScenario().onActivity(activity -> mActivity = activity);

        PdfUtils.setInlinePdfV2EditEnabledForTesting(true);
        mPdfPageView = LayoutInflater.from(mActivity).inflate(R.layout.pdf_page, null);
        mPdfToolbarCoordinator = new PdfToolbarCoordinator(mPdfPageView, mDelegate);
        mPdfToolbarCoordinator.onDocumentLoaded(PAGE_COUNT, TITLE);
        mPdfToolbarCoordinator.onViewportChanged(
                Integer.parseInt(INITIAL_PAGE_NUMBER) - 1, /* zoomLevel= */ 1); // 0-indexed
    }

    private void setToolbarWidth(int widthDp) {
        PdfToolbar toolbar = mPdfPageView.findViewById(R.id.pdf_toolbar);
        setToolbarWidth(toolbar, widthDp);
    }

    private void setToolbarWidth(PdfToolbar toolbar, int widthDp) {
        float density = mActivity.getResources().getDisplayMetrics().density;
        int widthPx = (int) (widthDp * density);
        toolbar.measure(
                View.MeasureSpec.makeMeasureSpec(widthPx, View.MeasureSpec.EXACTLY),
                View.MeasureSpec.makeMeasureSpec(56, View.MeasureSpec.EXACTLY));
        toolbar.layout(0, 0, widthPx, 56);
    }

    @Test
    public void testPageNumberEdit() {
        EditText currentPage = mPdfPageView.findViewById(R.id.current_page);
        int targetPage = Integer.parseInt(INITIAL_PAGE_NUMBER) + 1;
        // Simulate typing valid page and submitting
        currentPage.requestFocus();
        currentPage.setText(String.valueOf(targetPage));
        currentPage.onEditorAction(EditorInfo.IME_ACTION_GO);

        // Should navigate to 0-indexed target page
        verify(mDelegate).navigateToPage(targetPage - 1);

        // Verify it loses focus
        assertFalse(currentPage.isFocused());
    }

    @Test
    public void testPageNumberEdit_invalid() {
        EditText currentPage = mPdfPageView.findViewById(R.id.current_page);

        // Out of bounds high
        currentPage.requestFocus();
        currentPage.setText(String.valueOf(PAGE_COUNT + 1));
        currentPage.onEditorAction(EditorInfo.IME_ACTION_GO);
        // Should NOT navigate
        verify(mDelegate, never()).navigateToPage(PAGE_COUNT); // 0-indexed
        // Should revert to initial page number
        assertEquals(INITIAL_PAGE_NUMBER, currentPage.getText().toString());
        assertFalse(currentPage.isFocused());

        // Out of bounds low
        currentPage.requestFocus();
        currentPage.setText("0");
        currentPage.onEditorAction(EditorInfo.IME_ACTION_GO);
        verify(mDelegate, never()).navigateToPage(-1); // 0-indexed
        // Should revert to initial page number
        assertEquals(INITIAL_PAGE_NUMBER, currentPage.getText().toString());
        assertFalse(currentPage.isFocused());

        // Number overflow / excessively large input string
        currentPage.requestFocus();
        currentPage.setText("7868768761");
        currentPage.onEditorAction(EditorInfo.IME_ACTION_GO);
        // Should revert to initial page number
        assertEquals(INITIAL_PAGE_NUMBER, currentPage.getText().toString());
        assertFalse(currentPage.isFocused());
    }

    @Test
    public void testViewportChanged() {
        mPdfToolbarCoordinator.onViewportChanged(/* firstVisiblePage= */ 5, /* zoomLevel= */ 1);
        TextView currentPage = mPdfPageView.findViewById(R.id.current_page);
        TextView pageCountDivider = mPdfPageView.findViewById(R.id.page_count_divider);
        TextView pageCount = mPdfPageView.findViewById(R.id.page_count);
        TextView zoomValue = mPdfPageView.findViewById(R.id.zoom_value);
        // Current page is firstVisiblePage + 1
        assertEquals(
                "6 / " + PAGE_COUNT,
                currentPage.getText().toString()
                        + pageCountDivider.getText().toString()
                        + pageCount.getText().toString());
        assertEquals("100%", zoomValue.getText().toString());
    }

    @Test
    public void testDefaultZoomNormalizedTo100Percent() {
        // Create a new coordinator and simulate initial document load with non-1.0 default zoom
        // (e.g. 0.6f)
        PdfToolbarCoordinator coordinator = new PdfToolbarCoordinator(mPdfPageView, mDelegate);
        coordinator.onDocumentLoaded(50, "sample.pdf");
        coordinator.setDefaultZoomLevel(0.6f);
        coordinator.onViewportChanged(0, 0.6f);

        TextView zoomValue = mPdfPageView.findViewById(R.id.zoom_value);
        // Initial zoom of 0.6f should be normalized and displayed as 100%
        assertEquals("100%", zoomValue.getText().toString());
        assertEquals(0.6f, coordinator.getDefaultZoomLevel(), 0.001f);

        // Zooming to 1.2f (2x default zoom) should read as 200%
        coordinator.onViewportChanged(0, 1.2f);
        assertEquals("200%", zoomValue.getText().toString());

        // Zooming to 0.3f (0.5x default zoom) should read as 50%
        coordinator.onViewportChanged(0, 0.3f);
        assertEquals("50%", zoomValue.getText().toString());
    }

    @Test
    public void testZoomButtonsScaleRelativeDefaultZoom() {
        PdfToolbarCoordinator coordinator = new PdfToolbarCoordinator(mPdfPageView, mDelegate);
        coordinator.onDocumentLoaded(50, "sample.pdf");
        coordinator.setDefaultZoomLevel(0.6f);
        coordinator.onViewportChanged(0, 0.6f); // Default zoom = 0.6f (100% display)

        View zoomIncreaseButton = mPdfPageView.findViewById(R.id.zoom_increase_button);
        zoomIncreaseButton.performClick();
        // Next display step after 1.0f is 1.1f -> engine zoom = 1.1f * 0.6f = 0.66f
        verify(mDelegate).changeZoomLevel(AdditionalMatchers.eq(1.1f * 0.6f, 0.001f));

        View zoomDecreaseButton = mPdfPageView.findViewById(R.id.zoom_decrease_button);
        zoomDecreaseButton.performClick();
        // Previous display step before 1.0f is 0.9f -> engine zoom = 0.9f * 0.6f = 0.54f
        verify(mDelegate).changeZoomLevel(AdditionalMatchers.eq(0.9f * 0.6f, 0.001f));
    }

    @Test
    public void testDocumentReloadResetsDefaultZoom() {
        PdfToolbarCoordinator coordinator = new PdfToolbarCoordinator(mPdfPageView, mDelegate);
        coordinator.onDocumentLoaded(50, "first.pdf");
        coordinator.setDefaultZoomLevel(0.6f);
        coordinator.onViewportChanged(0, 0.6f);
        assertEquals(0.6f, coordinator.getDefaultZoomLevel(), 0.001f);

        // Reload a new document with different initial zoom (e.g. 1.5f)
        coordinator.onDocumentLoaded(10, "second.pdf");
        assertEquals(-1.0f, coordinator.getDefaultZoomLevel(), 0.001f);

        coordinator.setDefaultZoomLevel(1.5f);
        coordinator.onViewportChanged(0, 1.5f);
        assertEquals(1.5f, coordinator.getDefaultZoomLevel(), 0.001f);
        TextView zoomValue = mPdfPageView.findViewById(R.id.zoom_value);
        assertEquals("100%", zoomValue.getText().toString());
    }

    @Test
    public void testOnViewportChanged_indexing() {
        // Input is 0-indexed (page 0), output should be 1-indexed ("1")
        mPdfToolbarCoordinator.onViewportChanged(0, 1);
        TextView currentPage = mPdfPageView.findViewById(R.id.current_page);
        assertEquals("1", currentPage.getText().toString());

        // Input is 0-indexed (page 5), output should be 1-indexed ("6")
        mPdfToolbarCoordinator.onViewportChanged(5, 1);
        assertEquals("6", currentPage.getText().toString());
    }

    @Test
    public void testViewInit() {
        TextView currentPage = mPdfPageView.findViewById(R.id.current_page);
        TextView pageCountDivider = mPdfPageView.findViewById(R.id.page_count_divider);
        TextView pageCount = mPdfPageView.findViewById(R.id.page_count);
        assertEquals(
                INITIAL_PAGE_NUMBER + " / " + PAGE_COUNT,
                currentPage.getText().toString()
                        + pageCountDivider.getText().toString()
                        + pageCount.getText().toString());
        TextView zoomValue = mPdfPageView.findViewById(R.id.zoom_value);
        assertEquals("100%", zoomValue.getText().toString());
    }

    @Test
    public void testCurrentPageAccessibilityNodeInfo() {
        EditText currentPage = mPdfPageView.findViewById(R.id.current_page);
        AccessibilityDelegateCompat delegate = ViewCompat.getAccessibilityDelegate(currentPage);
        assertNotNull(delegate);
        AccessibilityNodeInfoCompat info = AccessibilityNodeInfoCompat.obtain();
        delegate.onInitializeAccessibilityNodeInfo(currentPage, info);
        assertEquals("Page 50 of 100", info.getStateDescription().toString());

        mPdfToolbarCoordinator.onViewportChanged(9, 1.0f);
        info = AccessibilityNodeInfoCompat.obtain();
        delegate.onInitializeAccessibilityNodeInfo(currentPage, info);
        assertEquals("Page 10 of 100", info.getStateDescription().toString());

        mPdfToolbarCoordinator.onDocumentLoaded(200, "new_title.pdf");
        info = AccessibilityNodeInfoCompat.obtain();
        delegate.onInitializeAccessibilityNodeInfo(currentPage, info);
        assertEquals("Page 10 of 200", info.getStateDescription().toString());
    }

    // Regression test: onViewportChanged with a zoom value just below 5.0
    // formats as "500%" via "%.0f%%", which parses back to exactly 5.0f.  When the user then
    // clicks zoom-in, getNextEngineZoomLevel(5.0f, true) used to throw IndexOutOfBoundsException
    // because the while-loop advanced index to mZoomLevels.size().
    @Test
    public void testZoomIncrease_atMaxZoom_doesNotCrash() {
        mPdfToolbarCoordinator.onViewportChanged(0, 4.999f);
        View zoomIncreaseButton = mPdfPageView.findViewById(R.id.zoom_increase_button);
        // Should not throw and should clamp to the maximum zoom level (5.0f).
        zoomIncreaseButton.performClick();
        verify(mDelegate).changeZoomLevel(5.0f);
    }

    @Test
    public void testZoomButtonsEnablement_atBoundaries() {
        View zoomIncreaseButton = mPdfPageView.findViewById(R.id.zoom_increase_button);
        View zoomDecreaseButton = mPdfPageView.findViewById(R.id.zoom_decrease_button);

        // At minimum zoom (0.25f): decrease is disabled, increase is enabled.
        mPdfToolbarCoordinator.onViewportChanged(0, 0.25f);
        assertFalse(zoomDecreaseButton.isEnabled());
        assertTrue(zoomIncreaseButton.isEnabled());

        // Within ZOOM_EPSILON above minimum zoom (e.g. 0.254f <= 0.255f): decrease is disabled.
        mPdfToolbarCoordinator.onViewportChanged(0, 0.254f);
        assertFalse(zoomDecreaseButton.isEnabled());
        assertTrue(zoomIncreaseButton.isEnabled());

        // Beyond ZOOM_EPSILON above minimum zoom (e.g. 0.256f > 0.255f): decrease is enabled.
        mPdfToolbarCoordinator.onViewportChanged(0, 0.256f);
        assertTrue(zoomDecreaseButton.isEnabled());
        assertTrue(zoomIncreaseButton.isEnabled());

        // At maximum zoom (5.0f): increase is disabled, decrease is enabled.
        mPdfToolbarCoordinator.onViewportChanged(0, 5.0f);
        assertTrue(zoomDecreaseButton.isEnabled());
        assertFalse(zoomIncreaseButton.isEnabled());

        // Within ZOOM_EPSILON below maximum zoom (e.g. 4.996f >= 4.995f): increase is disabled.
        mPdfToolbarCoordinator.onViewportChanged(0, 4.996f);
        assertTrue(zoomDecreaseButton.isEnabled());
        assertFalse(zoomIncreaseButton.isEnabled());

        // Beyond ZOOM_EPSILON below maximum zoom (e.g. 4.994f < 4.995f): increase is enabled.
        mPdfToolbarCoordinator.onViewportChanged(0, 4.994f);
        assertTrue(zoomDecreaseButton.isEnabled());
        assertTrue(zoomIncreaseButton.isEnabled());
    }

    @Test
    public void testZoomWithFloatingPointImprecision() {
        View zoomIncreaseButton = mPdfPageView.findViewById(R.id.zoom_increase_button);
        View zoomDecreaseButton = mPdfPageView.findViewById(R.id.zoom_decrease_button);

        // Slightly above 0.33f (e.g. 0.331f) matches 0.33f and should step down to 0.25f
        mPdfToolbarCoordinator.onViewportChanged(0, 0.331f);
        zoomDecreaseButton.performClick();
        verify(mDelegate).changeZoomLevel(AdditionalMatchers.eq(0.25f, 0.001f));

        // Slightly below 0.33f (e.g. 0.329f) matches 0.33f and should step up to 0.5f
        mPdfToolbarCoordinator.onViewportChanged(0, 0.329f);
        zoomIncreaseButton.performClick();
        verify(mDelegate).changeZoomLevel(AdditionalMatchers.eq(0.5f, 0.001f));

        // Slightly below 1.0f (e.g. 0.999f) matches 1.0f and should step up to 1.1f
        mPdfToolbarCoordinator.onViewportChanged(0, 0.999f);
        zoomIncreaseButton.performClick();
        verify(mDelegate).changeZoomLevel(AdditionalMatchers.eq(1.1f, 0.001f));

        // Slightly above 1.0f (e.g. 1.001f) matches 1.0f and should step down to 0.9f
        mPdfToolbarCoordinator.onViewportChanged(0, 1.001f);
        zoomDecreaseButton.performClick();
        verify(mDelegate).changeZoomLevel(AdditionalMatchers.eq(0.9f, 0.001f));
    }

    @Test
    public void testTwoPagesPerRowToggle_convertsDisplayZoomToEngineZoom() {
        mPdfToolbarCoordinator = new PdfToolbarCoordinator(mPdfPageView, mDelegate);
        mPdfToolbarCoordinator.onDocumentLoaded(10, TITLE);
        mPdfToolbarCoordinator.setDefaultZoomLevel(0.5f);
        mPdfToolbarCoordinator.onViewportChanged(0, 1.0f); // display zoom = 1.0f / 0.5f = 2.0f

        ListView listView = openMoreMenu();
        View itemView = listView.getAdapter().getView(0, null, listView);

        itemView.performClick();
        // Display zoom is 2.0f; engine zoom passed to delegate should be 2.0f * 0.5f = 1.0f
        verify(mDelegate)
                .toggleTwoPagesPerRow(eq(true), AdditionalMatchers.eq(1.0f, 0.001f), eq(0));
    }

    @Test
    public void testZoomInClick_recordsMetric() {
        var histogramWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Android.Pdf.ToolbarAction", PdfToolbarAction.ZOOM_IN);
        View zoomIncreaseButton = mPdfPageView.findViewById(R.id.zoom_increase_button);
        zoomIncreaseButton.performClick();
        histogramWatcher.assertExpected();
    }

    @Test
    public void testZoomOutClick_recordsMetric() {
        var histogramWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Android.Pdf.ToolbarAction", PdfToolbarAction.ZOOM_OUT);
        View zoomDecreaseButton = mPdfPageView.findViewById(R.id.zoom_decrease_button);
        zoomDecreaseButton.performClick();
        histogramWatcher.assertExpected();
    }

    @Test
    public void testFitToPageToggle_recordsMetric() {
        View fitToPageButton = mPdfPageView.findViewById(R.id.fit_to_page_button);

        // First click (fit to page)
        var histogramWatcherFitToPage =
                HistogramWatcher.newSingleRecordWatcher(
                        "Android.Pdf.ToolbarAction", PdfToolbarAction.FIT_TO_PAGE);
        fitToPageButton.performClick();
        histogramWatcherFitToPage.assertExpected();

        // Second click (fit to width)
        var histogramWatcherFitToWidth =
                HistogramWatcher.newSingleRecordWatcher(
                        "Android.Pdf.ToolbarAction", PdfToolbarAction.FIT_TO_WIDTH);
        fitToPageButton.performClick();
        histogramWatcherFitToWidth.assertExpected();
    }

    @Test
    public void testFitToPageViaMenu_recordsMetric() {
        // Layout narrow to hide fit-to-page button and show it in the menu
        setToolbarWidth(680);

        ListView listView = openMoreMenu();
        View fitItemView = null;
        for (int i = 0; i < listView.getAdapter().getCount(); i++) {
            View itemView = listView.getAdapter().getView(i, null, listView);
            TextView textView = itemView.findViewById(R.id.menu_item_text);
            String text = textView.getText().toString();
            if (text.equals(mActivity.getString(R.string.pdf_fit_page))
                    || text.equals(mActivity.getString(R.string.pdf_fit_width))) {
                fitItemView = itemView;
                break;
            }
        }
        assertNotNull("Fit to page menu item should be found", fitItemView);

        var histogramWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Android.Pdf.ToolbarAction", PdfToolbarAction.FIT_TO_PAGE);
        fitItemView.performClick();
        histogramWatcher.assertExpected();
    }

    @Test
    public void testPageNumberEdit_recordsMetric() {
        EditText currentPage = mPdfPageView.findViewById(R.id.current_page);
        assertTrue(currentPage.requestFocus());
        currentPage.setText("50");

        var histogramWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Android.Pdf.ToolbarAction", PdfToolbarAction.PAGE_NAVIGATION);
        currentPage.onEditorAction(EditorInfo.IME_ACTION_GO);
        histogramWatcher.assertExpected();
    }

    @Test
    public void testOnDocumentLoaded() {
        mPdfToolbarCoordinator.onDocumentLoaded(/* pageCount= */ 50, TITLE);
        TextView currentPage = mPdfPageView.findViewById(R.id.current_page);
        TextView pageCount = mPdfPageView.findViewById(R.id.page_count);
        // Current page remains default, total page count becomes 50
        assertEquals(INITIAL_PAGE_NUMBER, currentPage.getText().toString());
        assertEquals("50", pageCount.getText().toString());
        TextView title = mPdfPageView.findViewById(R.id.pdf_title);
        assertEquals("test_title.pdf", title.getText().toString());
    }

    @Test
    public void testFitToPageToggle() {
        // Default current page is 1-indexed, so pageIndex should be INITIAL_PAGE_NUMBER - 1.
        View fitToPageButton = mPdfPageView.findViewById(R.id.fit_to_page_button);
        int targetPageIndex = Integer.parseInt(INITIAL_PAGE_NUMBER) - 1;

        assertEquals(
                mActivity.getString(R.string.pdf_fit_page),
                fitToPageButton.getContentDescription().toString());

        // Initial state: click triggers fit-to-page and changes state to fit-to-width.
        fitToPageButton.performClick();
        verify(mDelegate).toggleFitToPage(true, targetPageIndex);
        assertEquals(
                mActivity.getString(R.string.pdf_fit_width),
                fitToPageButton.getContentDescription().toString());

        // Second click triggers fit-to-width and changes state back to fit-to-page.
        fitToPageButton.performClick();
        verify(mDelegate).toggleFitToPage(false, targetPageIndex);
        assertEquals(
                mActivity.getString(R.string.pdf_fit_page),
                fitToPageButton.getContentDescription().toString());
    }

    @Test
    public void testTwoPagesPerRowToggle_viaMenu_toggleBehavior() {
        // 1. Initial State: Single Page View is active (TWO_PAGES_PER_ROW_ACTIVE = false)
        ListView listView = openMoreMenu();
        assertNotNull("List view should be found", listView);

        // Verify first item is "Two-page view" and has NO checkmark
        View itemView = listView.getAdapter().getView(0, null, listView);
        TextView textView = itemView.findViewById(R.id.menu_item_text);
        assertEquals(
                mActivity.getString(R.string.pdf_two_page_view), textView.getText().toString());
        ImageView endIcon = itemView.findViewById(R.id.menu_item_end_icon);
        assertTrue(endIcon.getVisibility() == View.GONE || endIcon.getDrawable() == null);

        // Click "Two-page view" -> toggles to true
        itemView.performClick();
        verify(mDelegate)
                .toggleTwoPagesPerRow(true, 1.0f, Integer.parseInt(INITIAL_PAGE_NUMBER) - 1);

        // 2. Second State: Two Page View is active (TWO_PAGES_PER_ROW_ACTIVE = true)
        // Re-open the menu
        listView = openMoreMenu();

        // Verify first item is now "Single page view" and has NO checkmark
        itemView = listView.getAdapter().getView(0, null, listView);
        textView = itemView.findViewById(R.id.menu_item_text);
        assertEquals(
                mActivity.getString(R.string.pdf_single_page_view), textView.getText().toString());
        endIcon = itemView.findViewById(R.id.menu_item_end_icon);
        assertTrue(endIcon.getVisibility() == View.GONE || endIcon.getDrawable() == null);

        // Click "Single page view" -> toggles to false
        itemView.performClick();
        verify(mDelegate)
                .toggleTwoPagesPerRow(false, 1.0f, Integer.parseInt(INITIAL_PAGE_NUMBER) - 1);
    }

    @Test
    public void testTwoPagesPerRowToggle_landsOnFirstPage() {
        // Assume pages 3 and 4 (0-indexed 2 and 3) are visible in two-page view.
        // calculateCurrentPage sets firstVisiblePage to 2 (Page 3).
        mPdfToolbarCoordinator.onViewportChanged(2, 1.0f);
        TextView currentPage = mPdfPageView.findViewById(R.id.current_page);
        assertEquals("3", currentPage.getText().toString());

        // Toggle to two-page view
        ListView listView = openMoreMenu();
        View itemView = listView.getAdapter().getView(0, null, listView);
        itemView.performClick();
        verify(mDelegate).toggleTwoPagesPerRow(true, 1.0f, 2);

        // In two-page view, viewport reports page 2 (page 3)
        mPdfToolbarCoordinator.onViewportChanged(2, 1.0f);
        assertEquals("3", currentPage.getText().toString());

        // Toggle to single page view
        listView = openMoreMenu();
        itemView = listView.getAdapter().getView(0, null, listView);
        itemView.performClick();

        // Verify it switches to single page view landing on page 3 (0-indexed 2)
        verify(mDelegate).toggleTwoPagesPerRow(false, 1.0f, 2);
    }

    @Test
    public void testTwoPagesPerRowToggle_beforeViewportChanged() {
        mPdfToolbarCoordinator = new PdfToolbarCoordinator(mPdfPageView, mDelegate);
        ListView listView = openMoreMenu();
        View itemView = listView.getAdapter().getView(0, null, listView);

        itemView.performClick();
        verify(mDelegate).toggleTwoPagesPerRow(true, 1.0f, 0);
    }

    @Test
    public void testFitToPageToggle_beforeViewportChanged() {
        PdfToolbarCoordinator coordinator = new PdfToolbarCoordinator(mPdfPageView, mDelegate);
        View fitToPageButton = mPdfPageView.findViewById(R.id.fit_to_page_button);
        fitToPageButton.performClick();
        verify(mDelegate).toggleFitToPage(true, 0);
    }

    @Test
    public void testTwoPagesPerRowReset() {
        ListView listView = openMoreMenu();

        View itemView = listView.getAdapter().getView(0, null, listView);
        itemView.performClick();

        mPdfToolbarCoordinator.resetTwoPagesPerRow();
        // Re-open the menu
        listView = openMoreMenu();

        itemView = listView.getAdapter().getView(0, null, listView);
        TextView textView = itemView.findViewById(R.id.menu_item_text);
        assertEquals(
                mActivity.getString(R.string.pdf_two_page_view), textView.getText().toString());
    }

    @Test
    public void testOnDocumentLoaded_resetsTwoPagesPerRow() {
        ListView listView = openMoreMenu();
        View itemView = listView.getAdapter().getView(0, null, listView);
        itemView.performClick();

        // Reload and re-open the menu
        mPdfToolbarCoordinator.onDocumentLoaded(PAGE_COUNT, TITLE);
        listView = openMoreMenu();

        itemView = listView.getAdapter().getView(0, null, listView);
        TextView textView = itemView.findViewById(R.id.menu_item_text);
        assertEquals(
                mActivity.getString(R.string.pdf_two_page_view), textView.getText().toString());
    }

    @Test
    public void testOnDocumentLoaded_withoutResetViewState_preservesDefaultZoomAndTwoPagesPerRow() {
        mPdfToolbarCoordinator.setDefaultZoomLevel(0.6f);
        ListView listView = openMoreMenu();
        listView.getAdapter().getView(0, null, listView).performClick();
        assertTrue(mPdfToolbarCoordinator.isTwoPagesPerRowActiveForTesting());

        mPdfToolbarCoordinator.onDocumentLoaded(
                /* pageCount= */ 20, "updated.pdf", /* resetViewState= */ false);

        TextView pageCount = mPdfPageView.findViewById(R.id.page_count);
        TextView title = mPdfPageView.findViewById(R.id.pdf_title);
        assertEquals("20", pageCount.getText().toString());
        assertEquals("updated.pdf", title.getText().toString());
        assertEquals(0.6f, mPdfToolbarCoordinator.getDefaultZoomLevel(), 0.001f);
        assertTrue(mPdfToolbarCoordinator.isTwoPagesPerRowActiveForTesting());
    }

    @Test
    public void testAdaptiveHiding() {
        View downloadButton = mPdfPageView.findViewById(R.id.download_button);
        View doneButton = mPdfPageView.findViewById(R.id.done_button);
        View fitToPageButton = mPdfPageView.findViewById(R.id.fit_to_page_button);
        View zoomDecreaseButton = mPdfPageView.findViewById(R.id.zoom_decrease_button);
        View currentPage = mPdfPageView.findViewById(R.id.current_page);
        View editButton = mPdfPageView.findViewById(R.id.edit_button);
        View title = mPdfPageView.findViewById(R.id.pdf_title);

        View centerGroup = mPdfPageView.findViewById(R.id.pdf_toolbar_group_center);
        View navZoomDivider = mPdfPageView.findViewById(R.id.nav_zoom_divider);
        View zoomFitDivider = mPdfPageView.findViewById(R.id.zoom_fit_divider);
        View fitEditDivider = mPdfPageView.findViewById(R.id.fit_edit_divider);

        // State 1: Full toolbar (1280dp and 920dp, > 800dp + ~100dp Done slot) -> All visible,
        // Done slot reserved as INVISIBLE.
        for (int widthDp : new int[] {1280, 920}) {
            setToolbarWidth(widthDp);
            assertEquals(View.INVISIBLE, doneButton.getVisibility());
            assertEquals(
                    PdfUtils.isInlinePdfV2DownloadEnabled() ? View.VISIBLE : View.GONE,
                    downloadButton.getVisibility());
            assertEquals(View.VISIBLE, fitToPageButton.getVisibility());
            assertEquals(View.VISIBLE, zoomDecreaseButton.getVisibility());
            assertEquals(View.VISIBLE, currentPage.getVisibility());
            assertEquals(View.VISIBLE, editButton.getVisibility());
            assertEquals(View.VISIBLE, navZoomDivider.getVisibility());
            assertEquals(View.VISIBLE, zoomFitDivider.getVisibility());
            assertEquals(View.VISIBLE, fitEditDivider.getVisibility());
            assertEquals(View.VISIBLE, centerGroup.getVisibility());
        }

        // Verify title is constrained to center group
        ConstraintLayout.LayoutParams layoutParams =
                (ConstraintLayout.LayoutParams) title.getLayoutParams();
        assertEquals(R.id.pdf_toolbar_group_center, layoutParams.endToStart);

        // State 2: 880dp and 800dp (780dp-900dp) -> Download GONE, Fit/Zoom/Nav/Edit VISIBLE
        for (int widthDp : new int[] {880, 800}) {
            setToolbarWidth(widthDp);
            assertEquals(View.INVISIBLE, doneButton.getVisibility());
            assertEquals(View.GONE, downloadButton.getVisibility());
            assertEquals(View.VISIBLE, fitToPageButton.getVisibility());
            assertEquals(View.VISIBLE, zoomDecreaseButton.getVisibility());
            assertEquals(View.VISIBLE, currentPage.getVisibility());
            assertEquals(View.VISIBLE, editButton.getVisibility());
            assertEquals(View.VISIBLE, navZoomDivider.getVisibility());
            assertEquals(View.VISIBLE, zoomFitDivider.getVisibility());
            assertEquals(View.VISIBLE, fitEditDivider.getVisibility());
            assertEquals(View.VISIBLE, centerGroup.getVisibility());
        }

        // State 3: 750dp (720dp-780dp) -> Download and Fit GONE, Zoom/Nav/Edit VISIBLE
        setToolbarWidth(750);
        assertEquals(View.GONE, downloadButton.getVisibility());
        assertEquals(View.GONE, fitToPageButton.getVisibility());
        assertEquals(View.VISIBLE, zoomDecreaseButton.getVisibility());
        assertEquals(View.VISIBLE, currentPage.getVisibility());
        assertEquals(View.VISIBLE, editButton.getVisibility());
        assertEquals(View.VISIBLE, navZoomDivider.getVisibility());
        assertEquals(View.GONE, zoomFitDivider.getVisibility());
        assertEquals(View.VISIBLE, fitEditDivider.getVisibility());
        assertEquals(View.VISIBLE, centerGroup.getVisibility());

        // State 4: 600dp and 480dp (460dp-720dp) -> Download, Fit, Zoom GONE; Nav/Edit VISIBLE
        for (int widthDp : new int[] {600, 480}) {
            setToolbarWidth(widthDp);
            assertEquals(View.INVISIBLE, doneButton.getVisibility());
            assertEquals(View.GONE, downloadButton.getVisibility());
            assertEquals(View.GONE, fitToPageButton.getVisibility());
            assertEquals(View.GONE, zoomDecreaseButton.getVisibility());
            assertEquals(View.VISIBLE, currentPage.getVisibility());
            assertEquals(View.VISIBLE, editButton.getVisibility());
            assertEquals(View.GONE, navZoomDivider.getVisibility());
            assertEquals(View.GONE, zoomFitDivider.getVisibility());
            assertEquals(View.VISIBLE, fitEditDivider.getVisibility());
            assertEquals(View.VISIBLE, centerGroup.getVisibility());
        }

        // State 5: Narrow (344dp and 412dp, <= 460dp) -> All center gone (Edit -> FAB so it is
        // never the sole center icon), only print/menu/title and reserved Done slot remain
        for (int widthDp : new int[] {412, 344}) {
            setToolbarWidth(widthDp);
            assertEquals(View.INVISIBLE, doneButton.getVisibility());
            assertEquals(View.GONE, downloadButton.getVisibility());
            assertEquals(View.GONE, fitToPageButton.getVisibility());
            assertEquals(View.GONE, zoomDecreaseButton.getVisibility());
            assertEquals(View.GONE, currentPage.getVisibility());
            assertEquals(View.GONE, editButton.getVisibility());
            assertEquals(View.GONE, navZoomDivider.getVisibility());
            assertEquals(View.GONE, zoomFitDivider.getVisibility());
            assertEquals(View.GONE, fitEditDivider.getVisibility());
            assertEquals(View.GONE, centerGroup.getVisibility());
        }

        // Print and More menu should still be visible
        View printButton = mPdfPageView.findViewById(R.id.print_button);
        View moreMenuButton = mPdfPageView.findViewById(R.id.more_menu_button);
        assertEquals(View.VISIBLE, printButton.getVisibility());
        assertEquals(View.VISIBLE, moreMenuButton.getVisibility());

        // Verify title is now constrained to end group
        layoutParams = (ConstraintLayout.LayoutParams) title.getLayoutParams();
        assertEquals(R.id.pdf_toolbar_group_end, layoutParams.endToStart);
    }

    @Test
    public void testGetNextEngineZoomLevel_increase() {
        // Current zoom is 1.0f
        mPdfToolbarCoordinator.onViewportChanged(98, 1.0f);
        assertEquals(1.1f, mPdfToolbarCoordinator.getNextEngineZoomLevel(true), 0.001f);

        // Zoom level not in list: 1.05f
        mPdfToolbarCoordinator.onViewportChanged(98, 1.05f);
        assertEquals(1.1f, mPdfToolbarCoordinator.getNextEngineZoomLevel(true), 0.001f);
    }

    @Test
    public void testGetNextEngineZoomLevel_decrease() {
        // Current zoom is 1.0f
        mPdfToolbarCoordinator.onViewportChanged(98, 1.0f);
        assertEquals(0.9f, mPdfToolbarCoordinator.getNextEngineZoomLevel(false), 0.001f);

        // Zoom level not in list: 1.05f
        mPdfToolbarCoordinator.onViewportChanged(98, 1.05f);
        assertEquals(1.0f, mPdfToolbarCoordinator.getNextEngineZoomLevel(false), 0.001f);
    }

    @Test
    public void testGetNextEngineZoomLevel_boundary() {
        // Max zoom is 5.0f
        mPdfToolbarCoordinator.onViewportChanged(98, 5.0f);
        assertNull(mPdfToolbarCoordinator.getNextEngineZoomLevel(true));

        // Min zoom is 0.25f
        mPdfToolbarCoordinator.onViewportChanged(98, 0.25f);
        assertNull(mPdfToolbarCoordinator.getNextEngineZoomLevel(false));
    }

    @Test
    public void testDownloadViaMenu() {
        // Layout narrow to hide download button and show it in the menu.
        setToolbarWidth(780);

        View downloadButton = mPdfPageView.findViewById(R.id.download_button);
        assertNotNull("Download button should not be null", downloadButton);
        assertEquals(View.GONE, downloadButton.getVisibility());

        ListView listView = openMoreMenu();
        View downloadItemView = null;
        for (int i = 0; i < listView.getAdapter().getCount(); i++) {
            View itemView = listView.getAdapter().getView(i, null, listView);
            TextView textView = itemView.findViewById(R.id.menu_item_text);
            if (textView != null
                    && textView.getText()
                            .toString()
                            .equals(mActivity.getString(R.string.pdf_download))) {
                downloadItemView = itemView;
                break;
            }
        }
        assertNotNull("Download menu item should be found", downloadItemView);

        var histogramWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Android.Pdf.ToolbarAction", PdfToolbarAction.DOWNLOAD_ORIGINAL);
        downloadItemView.performClick();
        verify(mDelegate).download();
        histogramWatcher.assertExpected();
    }

    @Test
    public void testDownloadButtonClick_WithoutChanges_DownloadsImmediately() {
        // Wide screen (e.g. 920dp) where download button should be directly visible on the toolbar.
        setToolbarWidth(920);
        when(mDelegate.hasChanges()).thenReturn(false);
        View downloadButton = mPdfPageView.findViewById(R.id.download_button);
        assertNotNull("Download button should not be null", downloadButton);
        assertEquals(View.VISIBLE, downloadButton.getVisibility());

        var histogramWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Android.Pdf.ToolbarAction", PdfToolbarAction.DOWNLOAD_ORIGINAL);
        downloadButton.performClick();

        verify(mDelegate).download();
        assertNull(mPdfToolbarCoordinator.getDownloadListMenuForTesting());
        histogramWatcher.assertExpected();
    }

    @Test
    public void testDownloadButtonClick_WithChanges_SelectsEditedOption() {
        when(mDelegate.hasChanges()).thenReturn(true);
        when(mDelegate.getDownloadUrl()).thenReturn("https://example.com/test.pdf");
        ListMenuButton downloadButton = mPdfPageView.findViewById(R.id.download_button);
        assertNotNull("Download button should not be null", downloadButton);
        downloadButton.setAttachedToWindowForTesting();

        var noActionWatcher =
                HistogramWatcher.newBuilder().expectNoRecords("Android.Pdf.ToolbarAction").build();
        downloadButton.performClick();
        noActionWatcher.assertExpected();

        verify(mDelegate, never()).download();
        ListMenu menu = mPdfToolbarCoordinator.getDownloadListMenuForTesting();
        assertNotNull(menu);
        ListView listView = menu.getContentView().findViewById(R.id.menu_list);
        assertEquals(2, listView.getAdapter().getCount());

        var editedWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Android.Pdf.ToolbarAction", PdfToolbarAction.DOWNLOAD_EDITED);
        ListItem editedItem = (ListItem) listView.getAdapter().getItem(0);
        assertEquals(
                R.string.pdf_download_edited,
                editedItem.model.get(ListMenuItemProperties.TITLE_ID));
        editedItem.model.get(ListMenuItemProperties.CLICK_LISTENER).onClick(downloadButton);
        verify(mDelegate).download(/* includeAnnotations= */ true);
        editedWatcher.assertExpected();
    }

    @Test
    public void testDownloadButtonClick_WithChanges_SelectsOriginalOption() {
        when(mDelegate.hasChanges()).thenReturn(true);
        when(mDelegate.getDownloadUrl()).thenReturn("https://example.com/test.pdf");
        ListMenuButton downloadButton = mPdfPageView.findViewById(R.id.download_button);
        assertNotNull("Download button should not be null", downloadButton);
        downloadButton.setAttachedToWindowForTesting();

        var noActionWatcher =
                HistogramWatcher.newBuilder().expectNoRecords("Android.Pdf.ToolbarAction").build();
        downloadButton.performClick();
        noActionWatcher.assertExpected();

        verify(mDelegate, never()).download();
        ListMenu menu = mPdfToolbarCoordinator.getDownloadListMenuForTesting();
        assertNotNull(menu);
        ListView listView = menu.getContentView().findViewById(R.id.menu_list);
        assertEquals(2, listView.getAdapter().getCount());

        var originalWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Android.Pdf.ToolbarAction", PdfToolbarAction.DOWNLOAD_ORIGINAL);
        ListItem originalItem = (ListItem) listView.getAdapter().getItem(1);
        assertEquals(
                R.string.pdf_download_original,
                originalItem.model.get(ListMenuItemProperties.TITLE_ID));
        originalItem.model.get(ListMenuItemProperties.CLICK_LISTENER).onClick(downloadButton);
        verify(mDelegate).download(/* includeAnnotations= */ false);
        originalWatcher.assertExpected();
    }

    @Test
    public void testDownloadButtonClick_WithChanges_LocalPdf_DownloadsImmediately() {
        when(mDelegate.hasChanges()).thenReturn(true);
        when(mDelegate.getDownloadUrl()).thenReturn(null);
        ListMenuButton downloadButton = mPdfPageView.findViewById(R.id.download_button);
        assertNotNull("Download button should not be null", downloadButton);
        downloadButton.setAttachedToWindowForTesting();

        var histogramWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Android.Pdf.ToolbarAction", PdfToolbarAction.DOWNLOAD_EDITED);
        downloadButton.performClick();

        verify(mDelegate).download();
        assertNull(mPdfToolbarCoordinator.getDownloadListMenuForTesting());
        histogramWatcher.assertExpected();
    }

    @Test
    public void testDestroy_DismissesAndClearsMenus() {
        when(mDelegate.hasChanges()).thenReturn(true);
        when(mDelegate.getDownloadUrl()).thenReturn("https://example.com/test.pdf");
        ListMenuButton downloadButton = mPdfPageView.findViewById(R.id.download_button);
        assertNotNull(downloadButton);
        downloadButton.setAttachedToWindowForTesting();

        downloadButton.performClick();
        assertNotNull(mPdfToolbarCoordinator.getDownloadListMenuForTesting());

        mPdfToolbarCoordinator.destroy();
        assertNull(mPdfToolbarCoordinator.getDownloadListMenuForTesting());
        assertNull(mPdfToolbarCoordinator.getListMenuForTesting());
    }

    @Test
    public void testDownloadViaMenu_WithChanges_ShowsSubmenuOptions() {
        setToolbarWidth(780);
        when(mDelegate.hasChanges()).thenReturn(true);
        when(mDelegate.getDownloadUrl()).thenReturn("https://example.com/test.pdf");
        HierarchicalMenuController.setDrillDownOverrideValueForTesting(true);

        ListMenuButton moreMenuButton = mPdfPageView.findViewById(R.id.more_menu_button);
        ListView listView = openMoreMenu();
        assertTrue(moreMenuButton.getHost().isMenuShowing());

        ListItem downloadItem = (ListItem) listView.getAdapter().getItem(0);
        assertEquals(
                mActivity.getString(R.string.pdf_download),
                downloadItem.model.get(ListMenuItemProperties.TITLE));

        // Trigger drill-down into the submenu (simulating ListView view reuse across
        // measure/layout).
        var noActionWatcher =
                HistogramWatcher.newBuilder().expectNoRecords("Android.Pdf.ToolbarAction").build();
        View downloadRow = listView.getAdapter().getView(0, null, listView);
        downloadRow = listView.getAdapter().getView(0, downloadRow, listView);
        downloadRow.performClick();
        assertTrue(moreMenuButton.getHost().isMenuShowing());
        noActionWatcher.assertExpected();

        View contentView = mPdfToolbarCoordinator.getListMenuForTesting().getContentView();
        ListView headerListView = contentView.findViewById(R.id.menu_header);
        assertEquals(1, headerListView.getAdapter().getCount());
        ListItem headerItem = (ListItem) headerListView.getAdapter().getItem(0);
        assertEquals(
                mActivity.getString(R.string.pdf_download),
                headerItem.model.get(ListMenuItemProperties.TITLE));

        assertEquals(2, listView.getAdapter().getCount());
        var editedWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Android.Pdf.ToolbarAction", PdfToolbarAction.DOWNLOAD_EDITED);
        ListItem editedItem = (ListItem) listView.getAdapter().getItem(0);
        assertEquals(
                R.string.pdf_download_edited,
                editedItem.model.get(ListMenuItemProperties.TITLE_ID));
        listView.getAdapter().getView(0, null, listView).performClick();
        verify(mDelegate).download(/* includeAnnotations= */ true);
        assertFalse(moreMenuButton.getHost().isMenuShowing());
        editedWatcher.assertExpected();

        // Reopen and drill down to verify the second option also triggers and dismisses the menu.
        listView = openMoreMenu();
        assertTrue(moreMenuButton.getHost().isMenuShowing());
        listView.getAdapter().getView(0, null, listView).performClick();

        var originalWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Android.Pdf.ToolbarAction", PdfToolbarAction.DOWNLOAD_ORIGINAL);
        ListItem originalItem = (ListItem) listView.getAdapter().getItem(1);
        assertEquals(
                R.string.pdf_download_original,
                originalItem.model.get(ListMenuItemProperties.TITLE_ID));
        listView.getAdapter().getView(1, null, listView).performClick();
        verify(mDelegate).download(/* includeAnnotations= */ false);
        assertFalse(moreMenuButton.getHost().isMenuShowing());
        originalWatcher.assertExpected();
    }

    @Test
    public void testDownloadViaMenu_WithChanges_LocalPdf_DownloadsDirectly() {
        setToolbarWidth(780);
        when(mDelegate.hasChanges()).thenReturn(true);
        when(mDelegate.getDownloadUrl()).thenReturn(null);

        ListMenuButton moreMenuButton = mPdfPageView.findViewById(R.id.more_menu_button);
        ListView listView = openMoreMenu();
        ListItem downloadItem = (ListItem) listView.getAdapter().getItem(0);
        assertEquals(
                R.string.pdf_download, downloadItem.model.get(ListMenuItemProperties.TITLE_ID));
        assertFalse(
                downloadItem
                        .model
                        .getAllProperties()
                        .contains(ListMenuSubmenuItemProperties.SUBMENU_PROVIDER));

        var histogramWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Android.Pdf.ToolbarAction", PdfToolbarAction.DOWNLOAD_EDITED);
        listView.getAdapter().getView(0, null, listView).performClick();
        verify(mDelegate).download();
        assertFalse(moreMenuButton.getHost().isMenuShowing());
        histogramWatcher.assertExpected();
    }

    @Test
    public void testDownloadViaMenu_NoChanges_DownloadsDirectly() {
        setToolbarWidth(780);
        when(mDelegate.hasChanges()).thenReturn(false);

        ListMenuButton moreMenuButton = mPdfPageView.findViewById(R.id.more_menu_button);
        ListView listView = openMoreMenu();
        ListItem downloadItem = (ListItem) listView.getAdapter().getItem(0);
        assertEquals(
                R.string.pdf_download, downloadItem.model.get(ListMenuItemProperties.TITLE_ID));
        assertFalse(
                downloadItem
                        .model
                        .getAllProperties()
                        .contains(ListMenuSubmenuItemProperties.SUBMENU_PROVIDER));

        var histogramWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Android.Pdf.ToolbarAction", PdfToolbarAction.DOWNLOAD_ORIGINAL);
        listView.getAdapter().getView(0, null, listView).performClick();
        verify(mDelegate).download();
        assertFalse(moreMenuButton.getHost().isMenuShowing());
        histogramWatcher.assertExpected();
    }

    @Test
    public void testPrintButtonClick() {
        View printButton = mPdfPageView.findViewById(R.id.print_button);
        assertNotNull("Print button should not be null", printButton);
        printButton.performClick();
        verify(mDelegate).print();
    }

    @Test
    public void testEditButtonClick() {
        View editButton = mPdfPageView.findViewById(R.id.edit_button);
        assertNotNull("Edit button should not be null", editButton);

        var histogramExpectation =
                HistogramWatcher.newSingleRecordWatcher(
                        "Android.Pdf.ToolbarAction", PdfToolbarAction.ANNOTATION);

        // Initial state: EDIT_MODE_ACTIVE is false (default)
        // Click should enter edit mode, calling enterEditMode()
        editButton.performClick();
        verify(mDelegate).enterEditMode();
        histogramExpectation.assertExpected();

        // Now set the model to active (simulating delegate callback -> coordinator -> model update)
        mPdfToolbarCoordinator.setEditModeActive(true);

        histogramExpectation =
                HistogramWatcher.newBuilder().expectNoRecords("Android.Pdf.ToolbarAction").build();

        // Click again while already in edit mode: should NOT exit edit mode or call exitEditMode()
        editButton.performClick();
        verify(mDelegate, never()).exitEditMode();
        histogramExpectation.assertExpected();
    }

    @Test
    public void testEditButton_EditDisabled() {
        PdfUtils.setInlinePdfV2EditEnabledForTesting(false);
        View pageView = LayoutInflater.from(mActivity).inflate(R.layout.pdf_page, null);
        PdfToolbarCoordinator coordinator = new PdfToolbarCoordinator(pageView, mDelegate);
        PdfToolbar toolbar = pageView.findViewById(R.id.pdf_toolbar);
        View editButton = pageView.findViewById(R.id.edit_button);
        View doneButton = pageView.findViewById(R.id.done_button);
        View downloadButton = pageView.findViewById(R.id.download_button);
        View fitEditDivider = pageView.findViewById(R.id.fit_edit_divider);

        // When edit is disabled, edit_button, fit_edit_divider, and done_button are GONE (no Done
        // slot reserved), so Download remains visible at 850dp (> 800dp).
        setToolbarWidth(toolbar, 850);

        assertEquals(View.GONE, editButton.getVisibility());
        assertEquals(View.GONE, doneButton.getVisibility());
        assertEquals(View.GONE, fitEditDivider.getVisibility());
        assertEquals(
                PdfUtils.isInlinePdfV2DownloadEnabled() ? View.VISIBLE : View.GONE,
                downloadButton.getVisibility());
    }

    @Test
    @DisableFeatures(ChromeFeatureList.INLINE_PDF_V2_DOWNLOAD)
    public void testDownloadButton_FeatureDisabled() {
        View downloadButton = mPdfPageView.findViewById(R.id.download_button);

        // Wide screen (e.g. 920dp) -> Should still be GONE because feature is disabled
        setToolbarWidth(920);
        assertEquals(View.GONE, downloadButton.getVisibility());

        // Narrow screen (e.g. 780dp) -> Should not appear in the overflow menu
        setToolbarWidth(780);
        assertEquals(View.GONE, downloadButton.getVisibility());

        ListView listView = openMoreMenu();
        for (int i = 0; i < listView.getAdapter().getCount(); i++) {
            View itemView = listView.getAdapter().getView(i, null, listView);
            TextView textView = itemView.findViewById(R.id.menu_item_text);
            if (textView != null) {
                assertFalse(
                        "Download item should not be in menu when feature is disabled",
                        textView.getText()
                                .toString()
                                .equals(mActivity.getString(R.string.pdf_download)));
            }
        }
    }

    @Test
    public void testDoneButtonVisibilityAndClick() {
        View doneButton = mPdfPageView.findViewById(R.id.done_button);
        View editButton = mPdfPageView.findViewById(R.id.edit_button);
        assertNotNull("Done button should not be null", doneButton);

        // 1. Initial State: Edit mode inactive, wide screen -> Done slot reserved (INVISIBLE)
        setToolbarWidth(1000);
        assertEquals(View.INVISIBLE, doneButton.getVisibility());

        // 2. Wide screen, Edit mode active -> Both Done and Edit buttons VISIBLE
        mPdfToolbarCoordinator.setEditModeActive(true);
        assertEquals(View.VISIBLE, editButton.getVisibility());
        assertEquals(View.VISIBLE, doneButton.getVisibility());

        // 3. Narrow screen (edit button hidden), Edit mode active -> Done button still VISIBLE
        setToolbarWidth(344);
        assertEquals(View.GONE, editButton.getVisibility());
        assertEquals(View.VISIBLE, doneButton.getVisibility());

        // 4. Click Done button -> should call exitEditMode()
        doneButton.performClick();
        verify(mDelegate).exitEditMode();

        // 5. Narrow screen, Edit mode inactive -> Done slot reserved (INVISIBLE), Edit still GONE
        mPdfToolbarCoordinator.setEditModeActive(false);
        assertEquals(View.INVISIBLE, doneButton.getVisibility());
        assertEquals(View.GONE, editButton.getVisibility());
    }

    @Test
    public void testEditModeVisibility_WideAndNarrow() {
        PdfToolbar toolbar = mPdfPageView.findViewById(R.id.pdf_toolbar);
        View title = mPdfPageView.findViewById(R.id.pdf_title);
        View centerGroup = mPdfPageView.findViewById(R.id.pdf_toolbar_group_center);
        ViewGroup endGroup = mPdfPageView.findViewById(R.id.pdf_toolbar_group_end);
        View downloadButton = mPdfPageView.findViewById(R.id.download_button);
        View fitToPageButton = mPdfPageView.findViewById(R.id.fit_to_page_button);
        View zoomDecreaseButton = mPdfPageView.findViewById(R.id.zoom_decrease_button);
        View currentPage = mPdfPageView.findViewById(R.id.current_page);
        View editButton = mPdfPageView.findViewById(R.id.edit_button);
        View fitEditDivider = mPdfPageView.findViewById(R.id.fit_edit_divider);
        View doneButton = mPdfPageView.findViewById(R.id.done_button);

        // Verify every approved UX breakpoint (1280, 920, 880, 800, 600, 480, 344): the Done slot
        // is always reserved when annotation is off (INVISIBLE), so entering/exiting edit mode
        // never hides controls or shifts title/center/end bounds.
        int[] uxWidthsDp = {1280, 920, 880, 800, 600, 480, 344};
        boolean[] expectDownload = {true, true, false, false, false, false, false};
        boolean[] expectFitAndZoom = {true, true, true, true, false, false, false};
        boolean[] expectNavAndEdit = {true, true, true, true, true, true, false};

        for (int i = 0; i < uxWidthsDp.length; i++) {
            int widthDp = uxWidthsDp[i];
            String ctx = "width=" + widthDp + "dp";
            mPdfToolbarCoordinator.setEditModeActive(false);
            setToolbarWidth(toolbar, widthDp);

            assertEquals(ctx, View.INVISIBLE, doneButton.getVisibility());
            assertEquals(
                    ctx,
                    expectDownload[i] && PdfUtils.isInlinePdfV2DownloadEnabled()
                            ? View.VISIBLE
                            : View.GONE,
                    downloadButton.getVisibility());
            assertEquals(
                    ctx,
                    expectFitAndZoom[i] ? View.VISIBLE : View.GONE,
                    fitToPageButton.getVisibility());
            assertEquals(
                    ctx,
                    expectFitAndZoom[i] ? View.VISIBLE : View.GONE,
                    zoomDecreaseButton.getVisibility());
            assertEquals(
                    ctx,
                    expectNavAndEdit[i] ? View.VISIBLE : View.GONE,
                    currentPage.getVisibility());
            assertEquals(
                    ctx,
                    expectNavAndEdit[i] ? View.VISIBLE : View.GONE,
                    editButton.getVisibility());
            assertEquals(
                    ctx,
                    expectNavAndEdit[i] ? View.VISIBLE : View.GONE,
                    fitEditDivider.getVisibility());

            int titleRightOff = title.getRight();
            int centerLeftOff = centerGroup.getLeft();
            int centerRightOff = centerGroup.getRight();
            int endLeftOff = endGroup.getLeft();
            int endRightOff = endGroup.getRight();

            mPdfToolbarCoordinator.setEditModeActive(true);
            setToolbarWidth(toolbar, widthDp);

            assertEquals(ctx, View.VISIBLE, doneButton.getVisibility());
            assertEquals(
                    ctx,
                    expectDownload[i] && PdfUtils.isInlinePdfV2DownloadEnabled()
                            ? View.VISIBLE
                            : View.GONE,
                    downloadButton.getVisibility());
            assertEquals(
                    ctx,
                    expectFitAndZoom[i] ? View.VISIBLE : View.GONE,
                    fitToPageButton.getVisibility());
            assertEquals(
                    ctx,
                    expectFitAndZoom[i] ? View.VISIBLE : View.GONE,
                    zoomDecreaseButton.getVisibility());
            assertEquals(
                    ctx,
                    expectNavAndEdit[i] ? View.VISIBLE : View.GONE,
                    currentPage.getVisibility());
            assertEquals(
                    ctx,
                    expectNavAndEdit[i] ? View.VISIBLE : View.GONE,
                    editButton.getVisibility());
            assertEquals(
                    "title must not shift on edit toggle (" + ctx + ")",
                    titleRightOff,
                    title.getRight());
            assertEquals(
                    "centerGroup left must not shift on edit toggle (" + ctx + ")",
                    centerLeftOff,
                    centerGroup.getLeft());
            assertEquals(
                    "centerGroup right must not shift on edit toggle (" + ctx + ")",
                    centerRightOff,
                    centerGroup.getRight());
            assertEquals(
                    "endGroup left must not shift on edit toggle (" + ctx + ")",
                    endLeftOff,
                    endGroup.getLeft());
            assertEquals(
                    "endGroup right must not shift on edit toggle (" + ctx + ")",
                    endRightOff,
                    endGroup.getRight());

            mPdfToolbarCoordinator.setEditModeActive(false);
            assertEquals(ctx, View.INVISIBLE, doneButton.getVisibility());
        }

        // Delegate notified true once (1280..480 all keep Edit visible) and false once (at 344dp).
        verify(mDelegate, times(1)).onEditButtonVisibilityChanged(true);
        verify(mDelegate, times(1)).onEditButtonVisibilityChanged(false);

        // Verify done_button is to the left of download_button with at least 8dp start margin.
        assertTrue(endGroup.indexOfChild(doneButton) < endGroup.indexOfChild(downloadButton));
        float density = mActivity.getResources().getDisplayMetrics().density;
        assertTrue(
                ((MarginLayoutParams) doneButton.getLayoutParams()).getMarginStart()
                        >= Math.round(8 * density));
    }

    @Test
    public void testEditModeEndGroupNotClippedAndCenterPositionedBetweenTitleAndEnd() {
        PdfToolbar toolbar = mPdfPageView.findViewById(R.id.pdf_toolbar);
        View toolbarLayout = mPdfPageView.findViewById(R.id.pdf_toolbar_layout);
        View title = mPdfPageView.findViewById(R.id.pdf_title);
        View centerGroup = mPdfPageView.findViewById(R.id.pdf_toolbar_group_center);
        View endGroup = mPdfPageView.findViewById(R.id.pdf_toolbar_group_end);
        TextView doneButton = mPdfPageView.findViewById(R.id.done_button);
        float density = mActivity.getResources().getDisplayMetrics().density;
        CharSequence defaultDoneText = doneButton.getText();
        String longLocalizedDone =
                "Concluir edição do documento PDF e salvar todas as alterações realizadas agora"
                        + " mesmo no arquivo de visualização";
        CharSequence[] doneLabels = {defaultDoneText, "Concluir edição", longLocalizedDone};

        int[] testWidthsDp = {
            344, 360, 412, 432, 455, 480, 521, 531, 545, 600, 601, 641, 672, 674, 721, 731, 750,
            760, 781, 791, 800, 850, 880, 901, 911, 920, 1000, 1280
        };
        // Use 4-digit page numbers and a long title across both default and longer localized
        // "Done" labels to verify pdf_title shrinks/ellipsizes rather than pushing or overlapping
        // centerGroup or clipping endGroup past pdf_toolbar_layout.
        mPdfToolbarCoordinator.onDocumentLoaded(
                9999, "Home_inspection_very_long_document_title_name.pdf");
        mPdfToolbarCoordinator.onViewportChanged(999, /* zoomLevel= */ 1.0f);

        for (CharSequence doneLabel : doneLabels) {
            mPdfToolbarCoordinator.setEditModeActive(true);
            doneButton.setText(doneLabel);
            doneButton.measure(
                    View.MeasureSpec.makeMeasureSpec(0, View.MeasureSpec.UNSPECIFIED),
                    View.MeasureSpec.makeMeasureSpec(56, View.MeasureSpec.EXACTLY));
            int expectedDoneWidth = doneButton.getMeasuredWidth();
            if (doneLabel.equals(longLocalizedDone)) {
                assertTrue(
                        "Long localized Done label should exceed 88dp minWidth",
                        expectedDoneWidth > Math.round(88 * density));
            } else {
                assertTrue(expectedDoneWidth >= Math.round(88 * density));
            }
            MarginLayoutParams doneParams = (MarginLayoutParams) doneButton.getLayoutParams();
            float doneReserveDp =
                    (expectedDoneWidth + doneParams.getMarginStart() + doneParams.getMarginEnd())
                            / density;

            for (int widthDp : testWidthsDp) {
                int readCenterVisibility = -1;
                int readTitleRight = -1;
                int readCenterLeft = -1;
                int readCenterRight = -1;
                int readEndLeft = -1;
                float measuredWidthDp = ((int) (widthDp * density)) / density;
                int expectedCenterVisibility =
                        measuredWidthDp - doneReserveDp
                                        > PdfToolbarCoordinator.THRESHOLD_NAV_EDIT_DP
                                ? View.VISIBLE
                                : View.GONE;
                for (boolean editMode : new boolean[] {false, true}) {
                    mPdfToolbarCoordinator.setEditModeActive(editMode);
                    setToolbarWidth(toolbar, widthDp);
                    String context =
                            "width=" + widthDp + "dp, editMode=" + editMode + ", done=" + doneLabel;
                    assertEquals(
                            context,
                            editMode ? View.VISIBLE : View.INVISIBLE,
                            doneButton.getVisibility());
                    assertEquals(
                            "done_button slot must be reserved and unclipped (" + context + ")",
                            expectedDoneWidth,
                            doneButton.getMeasuredWidth());
                    assertEquals(
                            "title must stay pinned to start (" + context + ")",
                            0,
                            title.getLeft());
                    assertEquals(
                            "unexpected centerGroup visibility (" + context + ")",
                            expectedCenterVisibility,
                            centerGroup.getVisibility());
                    if (centerGroup.getVisibility() == View.GONE) {
                        assertTrue(
                                "title must not overlap endGroup (" + context + ")",
                                title.getRight() <= endGroup.getLeft());
                    } else {
                        assertTrue(
                                "title must not overlap centerGroup (" + context + ")",
                                title.getRight() <= centerGroup.getLeft());
                        assertTrue(
                                "centerGroup must not overlap endGroup (" + context + ")",
                                centerGroup.getRight() <= endGroup.getLeft());
                    }
                    assertEquals(
                            "endGroup must fit flush within pdf_toolbar_layout (" + context + ")",
                            toolbarLayout.getMeasuredWidth(),
                            endGroup.getRight());

                    if (!editMode) {
                        readCenterVisibility = centerGroup.getVisibility();
                        readTitleRight = title.getRight();
                        readCenterLeft = centerGroup.getLeft();
                        readCenterRight = centerGroup.getRight();
                        readEndLeft = endGroup.getLeft();
                    } else {
                        assertEquals(
                                "centerGroup visibility must not change in edit mode ("
                                        + context
                                        + ")",
                                readCenterVisibility,
                                centerGroup.getVisibility());
                        assertEquals(
                                "title width must not shift in edit mode (" + context + ")",
                                readTitleRight,
                                title.getRight());
                        assertEquals(
                                "centerGroup left must not shift in edit mode (" + context + ")",
                                readCenterLeft,
                                centerGroup.getLeft());
                        assertEquals(
                                "centerGroup right must not shift in edit mode (" + context + ")",
                                readCenterRight,
                                centerGroup.getRight());
                        assertEquals(
                                "endGroup left must not shift in edit mode (" + context + ")",
                                readEndLeft,
                                endGroup.getLeft());
                    }
                }
            }
        }

        doneButton.setText(defaultDoneText);
        mPdfToolbarCoordinator.onDocumentLoaded(PAGE_COUNT, TITLE);
        mPdfToolbarCoordinator.onViewportChanged(49, /* zoomLevel= */ 1.0f);

        // At wide widths where Done fits in the right half without colliding with the center group,
        // entering edit mode must keep CENTER_IN_PARENT and not shift the center group.
        mPdfToolbarCoordinator.setEditModeActive(false);
        setToolbarWidth(toolbar, 1000);
        int readModeCenterLeft = centerGroup.getLeft();
        int readModeCenterRight = centerGroup.getRight();

        mPdfToolbarCoordinator.setEditModeActive(true);
        setToolbarWidth(toolbar, 1000);
        assertEquals(readModeCenterLeft, centerGroup.getLeft());
        assertEquals(readModeCenterRight, centerGroup.getRight());
        ConstraintLayout.LayoutParams wideCenterParams =
                (ConstraintLayout.LayoutParams) centerGroup.getLayoutParams();
        assertEquals(ConstraintLayout.LayoutParams.PARENT_ID, wideCenterParams.startToStart);
        assertEquals(ConstraintLayout.LayoutParams.PARENT_ID, wideCenterParams.endToEnd);

        // At 601dp (same center controls in read and edit mode, and availableWidth >= C + 2*E),
        // Done also fits in the right half without shifting the center group.
        mPdfToolbarCoordinator.setEditModeActive(false);
        setToolbarWidth(toolbar, 601);
        int mediumReadCenterLeft = centerGroup.getLeft();
        int mediumReadCenterRight = centerGroup.getRight();
        mPdfToolbarCoordinator.setEditModeActive(true);
        setToolbarWidth(toolbar, 601);
        assertEquals(mediumReadCenterLeft, centerGroup.getLeft());
        assertEquals(mediumReadCenterRight, centerGroup.getRight());

        // When availableWidth < C + 2*E (while still >= C + E), centerGroup switches to
        // CENTER_BEFORE_END so endGroup is unclipped and centerGroup sits cleanly before endGroup.
        int defaultInsetStart = toolbar.getContentInsetStart();
        int defaultInsetEnd = toolbar.getContentInsetEnd();
        int widthAllowancePx =
                toolbar.getMeasuredWidth() - toolbar.getPaddingLeft() - toolbar.getPaddingRight();
        int tightAvailablePx =
                centerGroup.getMeasuredWidth() + 2 * endGroup.getMeasuredWidth() - 10;
        toolbar.setContentInsetsRelative(widthAllowancePx - tightAvailablePx, 0);
        toolbar.requestLayout();
        setToolbarWidth(toolbar, 601);
        assertEquals(View.VISIBLE, centerGroup.getVisibility());
        ConstraintLayout.LayoutParams tightCenterParams =
                (ConstraintLayout.LayoutParams) centerGroup.getLayoutParams();
        assertEquals(ConstraintLayout.LayoutParams.UNSET, tightCenterParams.startToStart);
        assertEquals(ConstraintLayout.LayoutParams.UNSET, tightCenterParams.endToEnd);
        assertEquals(R.id.pdf_toolbar_group_end, tightCenterParams.endToStart);
        assertTrue(title.getRight() <= centerGroup.getLeft());
        assertEquals(endGroup.getLeft(), centerGroup.getRight());
        assertEquals(toolbarLayout.getMeasuredWidth(), endGroup.getRight());
        toolbar.setContentInsetsRelative(defaultInsetStart, defaultInsetEnd);
        toolbar.requestLayout();

        // At narrow widths where centerGroup is hidden, title stays pinned to the start edge and
        // endGroup stays pinned to the end edge in both read and edit modes.
        for (int narrowWidthDp : new int[] {344, 360}) {
            for (boolean editMode : new boolean[] {false, true}) {
                mPdfToolbarCoordinator.setEditModeActive(editMode);
                setToolbarWidth(toolbar, narrowWidthDp);
                assertEquals(View.GONE, centerGroup.getVisibility());
                assertEquals(0, title.getLeft());
                assertTrue(title.getRight() <= endGroup.getLeft());
                assertEquals(toolbarLayout.getMeasuredWidth(), endGroup.getRight());
            }
        }
    }

    @Test
    public void testSameWidthContentAndInsetChangesReevaluateLayoutMode() {
        PdfToolbar toolbar = mPdfPageView.findViewById(R.id.pdf_toolbar);
        View toolbarLayout = mPdfPageView.findViewById(R.id.pdf_toolbar_layout);
        View title = mPdfPageView.findViewById(R.id.pdf_title);
        View centerGroup = mPdfPageView.findViewById(R.id.pdf_toolbar_group_center);
        View endGroup = mPdfPageView.findViewById(R.id.pdf_toolbar_group_end);
        TextView doneButton = mPdfPageView.findViewById(R.id.done_button);
        CharSequence defaultDoneText = doneButton.getText();

        mPdfToolbarCoordinator.onDocumentLoaded(
                5, "Home_inspection_very_long_document_title_name.pdf");
        mPdfToolbarCoordinator.onViewportChanged(0, /* zoomLevel= */ 1.0f);
        mPdfToolbarCoordinator.setEditModeActive(true);
        // Stay at 620dp (inside the Nav + Edit adaptive band) across the entire test so adaptive
        // visibility does not hide/show controls and only same-width layout mode re-evaluation
        // runs.
        setToolbarWidth(toolbar, 620);

        int widthPx = toolbar.getMeasuredWidth();
        int baseDoneWidth = doneButton.getMeasuredWidth();
        int baseCenterWidth = centerGroup.getMeasuredWidth();
        int baseEndWidth = endGroup.getMeasuredWidth();
        int widthAllowancePx = widthPx - toolbar.getPaddingLeft() - toolbar.getPaddingRight();
        // Configure contentInsetStart so availableWidth is just 2px above C + 2*E: the toolbar
        // starts in CENTER_IN_PARENT, and any growth in C, E, or current content insets at the
        // SAME toolbar width requires downgrading to CENTER_BEFORE_END.
        int cuspInsetStart = widthAllowancePx - (baseCenterWidth + 2 * baseEndWidth + 2);
        toolbar.setContentInsetsRelative(cuspInsetStart, 0);
        toolbar.requestLayout();

        int exactWidthSpec = View.MeasureSpec.makeMeasureSpec(widthPx, View.MeasureSpec.EXACTLY);
        int exactHeightSpec = View.MeasureSpec.makeMeasureSpec(56, View.MeasureSpec.EXACTLY);
        toolbar.measure(exactWidthSpec, exactHeightSpec);
        toolbar.layout(0, 0, widthPx, 56);
        ConstraintLayout.LayoutParams centerParams =
                (ConstraintLayout.LayoutParams) centerGroup.getLayoutParams();
        assertEquals(ConstraintLayout.LayoutParams.PARENT_ID, centerParams.startToStart);
        assertEquals(ConstraintLayout.LayoutParams.PARENT_ID, centerParams.endToEnd);

        // 1. Page count grows ("1 / 5" -> "99 / 999999") at the SAME toolbar width.
        mPdfToolbarCoordinator.onDocumentLoaded(
                999999, "Home_inspection_very_long_document_title_name.pdf");
        mPdfToolbarCoordinator.onViewportChanged(98, /* zoomLevel= */ 1.0f);
        toolbar.measure(exactWidthSpec, exactHeightSpec);
        toolbar.layout(0, 0, widthPx, 56);
        assertTrue(centerGroup.getMeasuredWidth() > baseCenterWidth + 2);
        centerParams = (ConstraintLayout.LayoutParams) centerGroup.getLayoutParams();
        assertEquals(ConstraintLayout.LayoutParams.UNSET, centerParams.startToStart);
        assertEquals(R.id.pdf_toolbar_group_end, centerParams.endToStart);
        assertTrue(title.getRight() <= centerGroup.getLeft());
        assertTrue(centerGroup.getRight() <= endGroup.getLeft());
        assertEquals(toolbarLayout.getMeasuredWidth(), endGroup.getRight());

        // Reset back to 1-digit page count at the same width -> restores CENTER_IN_PARENT.
        mPdfToolbarCoordinator.onDocumentLoaded(
                5, "Home_inspection_very_long_document_title_name.pdf");
        mPdfToolbarCoordinator.onViewportChanged(0, /* zoomLevel= */ 1.0f);
        toolbar.measure(exactWidthSpec, exactHeightSpec);
        toolbar.layout(0, 0, widthPx, 56);
        centerParams = (ConstraintLayout.LayoutParams) centerGroup.getLayoutParams();
        assertEquals(ConstraintLayout.LayoutParams.PARENT_ID, centerParams.startToStart);

        // 2. Localized Done text grows beyond minWidth at the SAME toolbar width.
        doneButton.setText(
                "Concluir edição do documento PDF e salvar todas as alterações realizadas agora"
                        + " mesmo no arquivo de visualização");
        doneButton.measure(
                View.MeasureSpec.makeMeasureSpec(0, View.MeasureSpec.UNSPECIFIED), exactHeightSpec);
        int expectedLongDoneWidth = doneButton.getMeasuredWidth();
        assertTrue(expectedLongDoneWidth > baseDoneWidth);
        toolbar.measure(exactWidthSpec, exactHeightSpec);
        toolbar.layout(0, 0, widthPx, 56);
        centerParams = (ConstraintLayout.LayoutParams) centerGroup.getLayoutParams();
        assertEquals(ConstraintLayout.LayoutParams.UNSET, centerParams.startToStart);
        assertEquals(R.id.pdf_toolbar_group_end, centerParams.endToStart);
        assertEquals(expectedLongDoneWidth, doneButton.getMeasuredWidth());
        assertTrue(title.getRight() <= centerGroup.getLeft());
        assertTrue(centerGroup.getRight() <= endGroup.getLeft());
        assertEquals(toolbarLayout.getMeasuredWidth(), endGroup.getRight());

        // Reset Done text back to default -> restores CENTER_IN_PARENT.
        doneButton.setText(defaultDoneText);
        toolbar.measure(exactWidthSpec, exactHeightSpec);
        toolbar.layout(0, 0, widthPx, 56);
        centerParams = (ConstraintLayout.LayoutParams) centerGroup.getLayoutParams();
        assertEquals(ConstraintLayout.LayoutParams.PARENT_ID, centerParams.startToStart);

        // 3. Adding a navigation icon increases Toolbar's current content inset at the SAME width.
        toolbar.setContentInsetStartWithNavigation(cuspInsetStart + 24);
        toolbar.setNavigationIcon(android.R.drawable.ic_menu_close_clear_cancel);
        toolbar.requestLayout();
        toolbar.measure(exactWidthSpec, exactHeightSpec);
        toolbar.layout(0, 0, widthPx, 56);
        centerParams = (ConstraintLayout.LayoutParams) centerGroup.getLayoutParams();
        assertEquals(ConstraintLayout.LayoutParams.UNSET, centerParams.startToStart);
        assertEquals(R.id.pdf_toolbar_group_end, centerParams.endToStart);
        assertTrue(title.getRight() <= centerGroup.getLeft());
        assertTrue(centerGroup.getRight() <= endGroup.getLeft());
        assertEquals(toolbarLayout.getMeasuredWidth(), endGroup.getRight());
    }

    @Test
    public void testPrintButtonClick_recordsMetric() {
        var histogramWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Android.Pdf.ToolbarAction", PdfToolbarAction.PRINT);
        View printButton = mPdfPageView.findViewById(R.id.print_button);
        printButton.performClick();
        histogramWatcher.assertExpected();
    }

    @Test
    public void testTwoPagesPerRowToggle_viaMenu_recordsMetric() {
        // Initial state is single page view (two page view inactive)
        ListView listView = openMoreMenu();
        View itemView = listView.getAdapter().getView(0, null, listView); // Two-page view item

        // Click "Two-page view" -> toggles to true, should record TWO_PAGE_VIEW
        var histogramWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Android.Pdf.ToolbarAction", PdfToolbarAction.TWO_PAGE_VIEW);
        itemView.performClick();
        histogramWatcher.assertExpected();

        // Reopen the menu
        listView = openMoreMenu();
        itemView = listView.getAdapter().getView(0, null, listView); // Single page view item

        // Click "Single page view" -> toggles to false, should record SINGLE_PAGE_VIEW
        histogramWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Android.Pdf.ToolbarAction", PdfToolbarAction.SINGLE_PAGE_VIEW);
        itemView.performClick();
        histogramWatcher.assertExpected();
    }

    @Test
    public void testDocumentPropertiesClick_recordsMetric() {
        ListView listView = openMoreMenu();
        View propertiesItemView = null;
        for (int i = 0; i < listView.getAdapter().getCount(); i++) {
            View itemView = listView.getAdapter().getView(i, null, listView);
            TextView textView = itemView.findViewById(R.id.menu_item_text);
            if (textView.getText()
                    .toString()
                    .equals(mActivity.getString(R.string.pdf_document_properties))) {
                propertiesItemView = itemView;
                break;
            }
        }
        assertNotNull("Document properties menu item should be found", propertiesItemView);

        var histogramWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Android.Pdf.ToolbarAction", PdfToolbarAction.DOCUMENT_PROPERTIES);
        propertiesItemView.performClick();
        histogramWatcher.assertExpected();
    }

    @Test
    public void testCustomZoom_validInRange() {
        EditText zoomValue = mPdfPageView.findViewById(R.id.zoom_value);
        View zoomDecreaseButton = mPdfPageView.findViewById(R.id.zoom_decrease_button);
        View zoomIncreaseButton = mPdfPageView.findViewById(R.id.zoom_increase_button);

        zoomValue.requestFocus();
        zoomValue.setText("150");
        zoomValue.clearFocus();

        assertEquals("150%", zoomValue.getText().toString());
        verify(mDelegate).changeZoomLevel(AdditionalMatchers.eq(1.5f, 0.001f));
        assertEquals(1.75f, mPdfToolbarCoordinator.getNextEngineZoomLevel(true), 0.001f);
        assertTrue(zoomDecreaseButton.isEnabled());
        assertTrue(zoomIncreaseButton.isEnabled());
    }

    @Test
    public void testCustomZoom_percentSuffixAccepted() {
        EditText zoomValue = mPdfPageView.findViewById(R.id.zoom_value);
        View zoomDecreaseButton = mPdfPageView.findViewById(R.id.zoom_decrease_button);
        View zoomIncreaseButton = mPdfPageView.findViewById(R.id.zoom_increase_button);

        zoomValue.requestFocus();
        zoomValue.setText("150%");
        zoomValue.clearFocus();

        assertEquals("150%", zoomValue.getText().toString());
        verify(mDelegate).changeZoomLevel(AdditionalMatchers.eq(1.5f, 0.001f));
        assertEquals(1.75f, mPdfToolbarCoordinator.getNextEngineZoomLevel(true), 0.001f);
        assertTrue(zoomDecreaseButton.isEnabled());
        assertTrue(zoomIncreaseButton.isEnabled());
    }

    @Test
    public void testCustomZoom_clampedToMax() {
        EditText zoomValue = mPdfPageView.findViewById(R.id.zoom_value);
        View zoomDecreaseButton = mPdfPageView.findViewById(R.id.zoom_decrease_button);
        View zoomIncreaseButton = mPdfPageView.findViewById(R.id.zoom_increase_button);

        zoomValue.requestFocus();
        zoomValue.setText("900");
        zoomValue.clearFocus();

        assertEquals("500%", zoomValue.getText().toString());
        verify(mDelegate).changeZoomLevel(AdditionalMatchers.eq(5.0f, 0.001f));
        assertNull(mPdfToolbarCoordinator.getNextEngineZoomLevel(true));
        assertTrue(zoomDecreaseButton.isEnabled());
        assertFalse(zoomIncreaseButton.isEnabled());
    }

    @Test
    public void testCustomZoom_clampedToMin() {
        EditText zoomValue = mPdfPageView.findViewById(R.id.zoom_value);
        View zoomDecreaseButton = mPdfPageView.findViewById(R.id.zoom_decrease_button);
        View zoomIncreaseButton = mPdfPageView.findViewById(R.id.zoom_increase_button);

        zoomValue.requestFocus();
        zoomValue.setText("10");
        zoomValue.clearFocus();

        assertEquals("25%", zoomValue.getText().toString());
        verify(mDelegate).changeZoomLevel(AdditionalMatchers.eq(0.25f, 0.001f));
        assertNull(mPdfToolbarCoordinator.getNextEngineZoomLevel(false));
        assertFalse(zoomDecreaseButton.isEnabled());
        assertTrue(zoomIncreaseButton.isEnabled());
    }

    @Test
    public void testCustomZoom_nonNumericReverts() {
        EditText zoomValue = mPdfPageView.findViewById(R.id.zoom_value);
        View zoomDecreaseButton = mPdfPageView.findViewById(R.id.zoom_decrease_button);
        View zoomIncreaseButton = mPdfPageView.findViewById(R.id.zoom_increase_button);

        zoomValue.requestFocus();
        zoomValue.setText("abc");
        zoomValue.clearFocus();

        assertEquals("100%", zoomValue.getText().toString());
        verify(mDelegate, never()).changeZoomLevel(anyFloat());
        assertEquals(1.1f, mPdfToolbarCoordinator.getNextEngineZoomLevel(true), 0.001f);
        assertTrue(zoomDecreaseButton.isEnabled());
        assertTrue(zoomIncreaseButton.isEnabled());
    }

    @Test
    public void testCustomZoom_overflowReverts() {
        EditText zoomValue = mPdfPageView.findViewById(R.id.zoom_value);
        View zoomDecreaseButton = mPdfPageView.findViewById(R.id.zoom_decrease_button);
        View zoomIncreaseButton = mPdfPageView.findViewById(R.id.zoom_increase_button);

        zoomValue.requestFocus();
        zoomValue.setText("99999999999");
        zoomValue.clearFocus();

        assertEquals("100%", zoomValue.getText().toString());
        verify(mDelegate, never()).changeZoomLevel(anyFloat());
        assertEquals(1.1f, mPdfToolbarCoordinator.getNextEngineZoomLevel(true), 0.001f);
        assertTrue(zoomDecreaseButton.isEnabled());
        assertTrue(zoomIncreaseButton.isEnabled());
    }

    @Test
    public void testCustomZoom_negativeIgnored() {
        EditText zoomValue = mPdfPageView.findViewById(R.id.zoom_value);
        View zoomDecreaseButton = mPdfPageView.findViewById(R.id.zoom_decrease_button);
        View zoomIncreaseButton = mPdfPageView.findViewById(R.id.zoom_increase_button);

        zoomValue.requestFocus();
        zoomValue.setText("-5");
        zoomValue.clearFocus();

        assertEquals("100%", zoomValue.getText().toString());
        verify(mDelegate, never()).changeZoomLevel(anyFloat());
        assertEquals(1.1f, mPdfToolbarCoordinator.getNextEngineZoomLevel(true), 0.001f);
        assertTrue(zoomDecreaseButton.isEnabled());
        assertTrue(zoomIncreaseButton.isEnabled());
    }

    @Test
    public void testCustomZoom_scalesWithNonDefaultZoomLevel() {
        mPdfToolbarCoordinator.setDefaultZoomLevel(1.5f);
        mPdfToolbarCoordinator.onViewportChanged(0, 1.5f);

        EditText zoomValue = mPdfPageView.findViewById(R.id.zoom_value);
        View zoomDecreaseButton = mPdfPageView.findViewById(R.id.zoom_decrease_button);
        View zoomIncreaseButton = mPdfPageView.findViewById(R.id.zoom_increase_button);

        zoomValue.requestFocus();
        zoomValue.setText("200");
        zoomValue.clearFocus();

        assertEquals("200%", zoomValue.getText().toString());
        verify(mDelegate).changeZoomLevel(AdditionalMatchers.eq(2.0f * 1.5f, 0.001f));
        assertEquals(2.5f * 1.5f, mPdfToolbarCoordinator.getNextEngineZoomLevel(true), 0.001f);
        assertTrue(zoomDecreaseButton.isEnabled());
        assertTrue(zoomIncreaseButton.isEnabled());
    }

    @Test
    public void testCustomZoom_textNotUpdatedWhileFocused() {
        EditText zoomValue = mPdfPageView.findViewById(R.id.zoom_value);

        assertTrue(zoomValue.requestFocus());
        mPdfToolbarCoordinator.onViewportChanged(0, 1.5f);
        assertEquals("100%", zoomValue.getText().toString());

        zoomValue.clearFocus();
        assertEquals("150%", zoomValue.getText().toString());
        verify(mDelegate, never()).changeZoomLevel(anyFloat());
    }

    @Test
    public void testCustomZoom_imeActionGoSubmits() {
        EditText zoomValue = mPdfPageView.findViewById(R.id.zoom_value);

        zoomValue.requestFocus();
        zoomValue.setText("150");
        zoomValue.onEditorAction(EditorInfo.IME_ACTION_GO);

        assertEquals("150%", zoomValue.getText().toString());
        verify(mDelegate).changeZoomLevel(AdditionalMatchers.eq(1.5f, 0.001f));
        assertEquals(1.75f, mPdfToolbarCoordinator.getNextEngineZoomLevel(true), 0.001f);
    }

    @Test
    public void testCustomZoom_numpadEnterSubmits() {
        EditText zoomValue = mPdfPageView.findViewById(R.id.zoom_value);

        zoomValue.requestFocus();
        zoomValue.setText("150");
        zoomValue.dispatchKeyEvent(
                new KeyEvent(KeyEvent.ACTION_DOWN, KeyEvent.KEYCODE_NUMPAD_ENTER));

        assertFalse(zoomValue.isFocused());
        assertEquals("150%", zoomValue.getText().toString());
        verify(mDelegate).changeZoomLevel(AdditionalMatchers.eq(1.5f, 0.001f));
    }

    @Test
    public void testZoomValueAccessibilityNodeInfo() {
        EditText zoomValue = mPdfPageView.findViewById(R.id.zoom_value);
        AccessibilityDelegateCompat delegate = ViewCompat.getAccessibilityDelegate(zoomValue);
        assertNotNull(delegate);
        AccessibilityNodeInfoCompat info = AccessibilityNodeInfoCompat.obtain();
        delegate.onInitializeAccessibilityNodeInfo(zoomValue, info);
        assertEquals(
                mActivity.getString(R.string.page_zoom_level_label, 100),
                info.getStateDescription().toString());

        mPdfToolbarCoordinator.onViewportChanged(0, 1.5f);
        info = AccessibilityNodeInfoCompat.obtain();
        delegate.onInitializeAccessibilityNodeInfo(zoomValue, info);
        assertEquals(
                mActivity.getString(R.string.page_zoom_level_label, 150),
                info.getStateDescription().toString());
    }

    @Test
    public void testCustomZoom_emptyReverts() {
        EditText zoomValue = mPdfPageView.findViewById(R.id.zoom_value);
        View zoomDecreaseButton = mPdfPageView.findViewById(R.id.zoom_decrease_button);
        View zoomIncreaseButton = mPdfPageView.findViewById(R.id.zoom_increase_button);

        zoomValue.requestFocus();
        zoomValue.setText("");
        zoomValue.clearFocus();

        assertEquals("100%", zoomValue.getText().toString());
        verify(mDelegate, never()).changeZoomLevel(anyFloat());
        assertEquals(1.1f, mPdfToolbarCoordinator.getNextEngineZoomLevel(true), 0.001f);
        assertTrue(zoomDecreaseButton.isEnabled());
        assertTrue(zoomIncreaseButton.isEnabled());
    }

    @Test
    public void testCustomZoom_recordsMetric() {
        EditText zoomValue = mPdfPageView.findViewById(R.id.zoom_value);

        var zoomInWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Android.Pdf.ToolbarAction", PdfToolbarAction.ZOOM_IN);
        zoomValue.requestFocus();
        zoomValue.setText("150");
        zoomValue.clearFocus();
        zoomInWatcher.assertExpected();

        var zoomOutWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Android.Pdf.ToolbarAction", PdfToolbarAction.ZOOM_OUT);
        zoomValue.requestFocus();
        zoomValue.setText("75");
        zoomValue.clearFocus();
        zoomOutWatcher.assertExpected();

        var noOpWatcher =
                HistogramWatcher.newBuilder().expectNoRecords("Android.Pdf.ToolbarAction").build();
        zoomValue.requestFocus();
        zoomValue.setText("75");
        zoomValue.clearFocus();
        noOpWatcher.assertExpected();
    }

    @Test
    public void testZoomValueFixedWidth() {
        EditText zoomValue = mPdfPageView.findViewById(R.id.zoom_value);
        float density = mActivity.getResources().getDisplayMetrics().density;
        int minWidthPx = Math.round(48 * density);

        setToolbarWidth(1000);
        int expectedWidth = zoomValue.getMeasuredWidth();
        assertTrue(expectedWidth >= minWidthPx);

        mPdfToolbarCoordinator.onViewportChanged(0, 0.75f);
        setToolbarWidth(1000);
        assertEquals("75%", zoomValue.getText().toString());
        assertEquals(expectedWidth, zoomValue.getMeasuredWidth());

        mPdfToolbarCoordinator.onViewportChanged(0, 1.0f);
        setToolbarWidth(1000);
        assertEquals("100%", zoomValue.getText().toString());
        assertEquals(expectedWidth, zoomValue.getMeasuredWidth());

        mPdfToolbarCoordinator.onViewportChanged(0, 5.0f);
        setToolbarWidth(1000);
        assertEquals("500%", zoomValue.getText().toString());
        assertEquals(expectedWidth, zoomValue.getMeasuredWidth());

        assertTrue(zoomValue.isSingleLine());
        assertTrue(zoomValue.isHorizontallyScrollable());
    }

    @Test
    public void testFitToPageToggle_maintainsWidth() {
        setToolbarWidth(1000);
        View fitToPageButton = mPdfPageView.findViewById(R.id.fit_to_page_button);
        int initialWidth = fitToPageButton.getMeasuredWidth();
        assertEquals(
                mActivity.getString(R.string.pdf_fit_page),
                fitToPageButton.getContentDescription());

        fitToPageButton.performClick();
        setToolbarWidth(1000);
        assertEquals(
                mActivity.getString(R.string.pdf_fit_width),
                fitToPageButton.getContentDescription());
        assertEquals(initialWidth, fitToPageButton.getMeasuredWidth());

        fitToPageButton.performClick();
        setToolbarWidth(1000);
        assertEquals(
                mActivity.getString(R.string.pdf_fit_page),
                fitToPageButton.getContentDescription());
        assertEquals(initialWidth, fitToPageButton.getMeasuredWidth());
    }

    @Test
    public void testOnMeasure_ignoresSameWidthOnContentChange() {
        setToolbarWidth(900);
        verify(mDelegate, times(1)).onEditButtonVisibilityChanged(true);

        // Changing page/zoom digit counts and re-measuring at the same width must not re-fire
        // onWidthChanged() or toggle the edit button.
        mPdfToolbarCoordinator.onDocumentLoaded(999, "Test.pdf");
        mPdfToolbarCoordinator.onViewportChanged(98, 2.5f);
        setToolbarWidth(900);
        verify(mDelegate, times(1)).onEditButtonVisibilityChanged(true);
    }

    @Test
    public void testButtonTooltipText_initialValues() {
        assertTooltipText(R.id.zoom_decrease_button, R.string.page_zoom_decrease_zoom_button_text);
        assertTooltipText(R.id.zoom_increase_button, R.string.page_zoom_increase_zoom_button_text);
        assertTooltipText(R.id.fit_to_page_button, R.string.pdf_fit_page);
        assertTooltipText(R.id.edit_button, R.string.pdf_draw);
        assertTooltipText(R.id.download_button, R.string.pdf_download);
        assertTooltipText(R.id.print_button, R.string.pdf_print);
        assertTooltipText(R.id.more_menu_button, R.string.more);
        assertEquals(
                mActivity.getString(R.string.pdf_download),
                mPdfPageView.findViewById(R.id.download_button).getContentDescription());
        assertEquals(
                mActivity.getString(R.string.pdf_print),
                mPdfPageView.findViewById(R.id.print_button).getContentDescription());
        assertEquals(
                mActivity.getString(R.string.more),
                mPdfPageView.findViewById(R.id.more_menu_button).getContentDescription());

        assertNull(mPdfPageView.findViewById(R.id.done_button).getTooltipText());
        assertNull(mPdfPageView.findViewById(R.id.current_page).getTooltipText());
        assertNull(mPdfPageView.findViewById(R.id.zoom_value).getTooltipText());
    }

    @Test
    public void testFitToPageToggle_updatesTooltipText() {
        assertTooltipText(R.id.fit_to_page_button, R.string.pdf_fit_page);

        View fitToPageButton = mPdfPageView.findViewById(R.id.fit_to_page_button);
        fitToPageButton.performClick();
        assertTooltipText(R.id.fit_to_page_button, R.string.pdf_fit_width);

        fitToPageButton.performClick();
        assertTooltipText(R.id.fit_to_page_button, R.string.pdf_fit_page);
    }

    @Test
    // Native graphics are needed for real text measurement and ellipsizing.
    @GraphicsMode(GraphicsMode.Mode.NATIVE)
    public void testTitleTooltipText_followsTitle() {
        TextView title = mPdfPageView.findViewById(R.id.pdf_title);
        setToolbarWidth(1000);
        assertNull(title.getTooltipText());

        String longTitle = "very_long_document_title_".repeat(15) + ".pdf";
        mPdfToolbarCoordinator.setTitle(longTitle);
        setToolbarWidth(1000);
        assertNotNull(title.getLayout());
        assertTrue(title.getLayout().getEllipsisCount(0) > 0);
        assertEquals(longTitle, title.getTooltipText());

        mPdfToolbarCoordinator.setTitle("short.pdf");
        setToolbarWidth(1000);
        assertNull(title.getTooltipText());

        mPdfToolbarCoordinator.setTitle("   ");
        assertNull(title.getTooltipText());

        mPdfToolbarCoordinator.setTitle("");
        assertNull(title.getTooltipText());
    }

    @Test
    public void testFitToPageToggleViaOverflowMenu_updatesTooltipText() {
        setToolbarWidth(600);
        View fitToPageButton = mPdfPageView.findViewById(R.id.fit_to_page_button);
        assertEquals(View.GONE, fitToPageButton.getVisibility());

        ListView listView = openMoreMenu();
        View fitItemView = null;
        for (int i = 0; i < listView.getAdapter().getCount(); i++) {
            View itemView = listView.getAdapter().getView(i, null, listView);
            TextView textView = itemView.findViewById(R.id.menu_item_text);
            if (textView != null
                    && textView.getText()
                            .toString()
                            .equals(mActivity.getString(R.string.pdf_fit_page))) {
                fitItemView = itemView;
                break;
            }
        }
        assertNotNull("Fit to page menu item should be found", fitItemView);
        fitItemView.performClick();

        setToolbarWidth(1000);
        assertEquals(View.VISIBLE, fitToPageButton.getVisibility());
        assertTooltipText(R.id.fit_to_page_button, R.string.pdf_fit_width);
    }

    private void assertTooltipText(@IdRes int viewId, @StringRes int stringId) {
        assertEquals(
                mActivity.getString(stringId), mPdfPageView.findViewById(viewId).getTooltipText());
    }

    private ListView openMoreMenu() {
        ListMenuButton menuButton = mPdfPageView.findViewById(R.id.more_menu_button);
        menuButton.setAttachedToWindowForTesting();
        menuButton.showMenu();
        View contentView = mPdfToolbarCoordinator.getListMenuForTesting().getContentView();
        return contentView.findViewById(R.id.menu_list);
    }
}
