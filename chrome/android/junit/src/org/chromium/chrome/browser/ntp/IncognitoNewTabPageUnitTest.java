// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.ntp;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.Mockito.atLeastOnce;
import static org.mockito.Mockito.doReturn;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;

import android.os.SystemClock;
import android.text.Layout;
import android.text.Spanned;
import android.text.style.ClickableSpan;
import android.view.InputDevice;
import android.view.MotionEvent;
import android.view.View;
import android.view.View.MeasureSpec;
import android.widget.FrameLayout;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;

import androidx.test.ext.junit.rules.ActivityScenarioRule;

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

import org.chromium.base.FakeTimeTestRule;
import org.chromium.base.lifetime.Destroyable;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.SettableMonotonicObservableSupplier;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.base.test.util.UserActionTester;
import org.chromium.chrome.browser.ntp.IncognitoNewTabPageView.IncognitoNewTabPageManager;
import org.chromium.chrome.browser.preloading.AndroidPrerenderManager;
import org.chromium.chrome.browser.preloading.AndroidPrerenderManagerJni;
import org.chromium.chrome.browser.preloading.PreloadingFeatureMap;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabHidingType;
import org.chromium.chrome.browser.tab.TabObserver;
import org.chromium.chrome.browser.tab.TabSelectionType;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;
import org.chromium.chrome.browser.ui.edge_to_edge.EdgeToEdgeController;
import org.chromium.chrome.browser.ui.native_page.NativePageHost;
import org.chromium.content_public.browser.WebContents;
import org.chromium.ui.base.TestActivity;
import org.chromium.ui.edge_to_edge.EdgeToEdgePadAdjuster;
import org.chromium.ui.widget.TextViewWithClickableSpans;

/** Unit test for {@link org.chromium.chrome.browser.ntp.IncognitoNewTabPage} */
@RunWith(BaseRobolectricTestRunner.class)
public class IncognitoNewTabPageUnitTest {
    @Rule
    public ActivityScenarioRule<TestActivity> mScenarioRule =
            new ActivityScenarioRule<>(TestActivity.class);

    @Rule public MockitoRule rule = MockitoJUnit.rule();

    @Rule public FakeTimeTestRule mFakeTimeTestRule = new FakeTimeTestRule();

    @Mock NativePageHost mHost;
    @Mock Profile mProfile;
    @Mock TabModelSelector mTabModelSelector;
    @Mock Tab mTab;
    @Mock Destroyable mMarginSupplier;
    @Mock IncognitoNewTabPageManager mIncognitoNtpManager;

    @Mock EdgeToEdgeController mEdgeToEdgeController;
    @Captor ArgumentCaptor<EdgeToEdgePadAdjuster> mEdgePadAdjusterCaptor;
    @Captor ArgumentCaptor<TabObserver> mTabObserverCaptor;

    private TestActivity mActivity;
    private IncognitoNewTabPage mIncognitoNtp;
    private UserActionTester mUserActionTester;
    private final SettableMonotonicObservableSupplier<EdgeToEdgeController> mEdgeToEdgeSupplier =
            ObservableSuppliers.createMonotonic();

    @Before
    public void setup() {
        mScenarioRule.getScenario().onActivity(activity -> mActivity = activity);

        doReturn(true).when(mProfile).isOffTheRecord();

        doReturn(mActivity).when(mHost).getContext();
        doReturn(mMarginSupplier).when(mHost).createDefaultMarginAdapter(any());

        IncognitoNewTabPage.setIncognitoNtpManagerForTesting(mIncognitoNtpManager);

        mIncognitoNtp =
                new IncognitoNewTabPage(
                        mActivity, mHost, mProfile, mTabModelSelector, mTab, mEdgeToEdgeSupplier);
        mUserActionTester = new UserActionTester();
    }

    @After
    public void tearDown() {
        mUserActionTester.tearDown();
    }

    @Test
    public void setupEdgeToEdgeWithInsets() {
        mEdgeToEdgeSupplier.set(mEdgeToEdgeController);
        verify(mEdgeToEdgeController).registerAdjuster(mEdgePadAdjusterCaptor.capture());

        // Simulate a new bottom insets is set.
        mEdgePadAdjusterCaptor.getValue().overrideBottomInset(100);

        ScrollView view = mIncognitoNtp.mIncognitoNewTabPageView.getScrollView();
        assertEquals("Bottom padding should be set. ", 100, view.getPaddingBottom());
        assertFalse(
                "ScrollView should not clip to padding under E2E mode.", view.getClipToPadding());
    }

    @Test
    public void setupEdgeToEdgeWithoutInsets() {
        mEdgeToEdgeSupplier.set(mEdgeToEdgeController);
        verify(mEdgeToEdgeController).registerAdjuster(mEdgePadAdjusterCaptor.capture());
        assertTrue("Incognito NTP should support E2E.", mIncognitoNtp.supportsEdgeToEdgeOnBottom());

        // Simulate a new bottom insets is set.
        mEdgePadAdjusterCaptor.getValue().overrideBottomInset(0);

        ScrollView view = mIncognitoNtp.mIncognitoNewTabPageView.getScrollView();
        assertEquals("Bottom padding should be set. ", 0, view.getPaddingBottom());
        assertTrue(
                "ScrollView should be clip to padding where there's no bottom insets.",
                view.getClipToPadding());
    }

    @Test
    public void testDescriptionViewLayoutAdaptsToViewWidth() {
        IncognitoDescriptionView descriptionView =
                mIncognitoNtp.getView().findViewById(R.id.new_tab_incognito_container);
        LinearLayout bulletpointsContainer =
                descriptionView.findViewById(R.id.new_tab_incognito_bulletpoints_container);

        float density = mActivity.getResources().getDisplayMetrics().density;

        // Simulate measuring the view at a narrow width (e.g. 580dp, as when vertical tabs is
        // shown).
        int narrowWidthPx = Math.round(580 * density);
        int heightPx = Math.round(800 * density);

        descriptionView.measure(
                MeasureSpec.makeMeasureSpec(narrowWidthPx, MeasureSpec.EXACTLY),
                MeasureSpec.makeMeasureSpec(heightPx, MeasureSpec.EXACTLY));

        // When view width is <= 720dp, bullet points should be stacked vertically (narrow layout).
        assertEquals(
                "Bullet points should be vertical when view width is narrow.",
                LinearLayout.VERTICAL,
                bulletpointsContainer.getOrientation());

        // Simulate measuring the view at a wide width (e.g. 800dp).
        int wideWidthPx = Math.round(800 * density);
        descriptionView.measure(
                MeasureSpec.makeMeasureSpec(wideWidthPx, MeasureSpec.EXACTLY),
                MeasureSpec.makeMeasureSpec(heightPx, MeasureSpec.EXACTLY));

        // When view width is > 720dp, bullet points should be horizontal (wide layout).
        assertEquals(
                "Bullet points should be horizontal when view width is wide.",
                LinearLayout.HORIZONTAL,
                bulletpointsContainer.getOrientation());
    }

    @Test
    public void testContextClickLearnMore_NarrowLayout() {
        mActivity.setContentView(mIncognitoNtp.getView());
        IncognitoDescriptionView descriptionView =
                mIncognitoNtp.getView().findViewById(R.id.new_tab_incognito_container);

        float density = mActivity.getResources().getDisplayMetrics().density;
        int narrowWidthPx = Math.round(580 * density);
        int heightPx = Math.round(800 * density);
        descriptionView.measure(
                MeasureSpec.makeMeasureSpec(narrowWidthPx, MeasureSpec.EXACTLY),
                MeasureSpec.makeMeasureSpec(heightPx, MeasureSpec.EXACTLY));
        descriptionView.layout(/* l= */ 0, /* t= */ 0, narrowWidthPx, heightPx);

        TextViewWithClickableSpans learnMore = descriptionView.findViewById(R.id.learn_more);
        float[] coords = getClickableSpanCenterCoordinates(learnMore);
        MotionEvent event = createSecondaryMouseClickEvent(coords[0], coords[1]);

        assertTrue(
                "Secondary mouse click (right-click) on Learn More in narrow layout should show a"
                        + " context menu.",
                learnMore.onGenericMotionEvent(event));
        event.recycle();
    }

    @Test
    public void testContextClickLearnMore_WideLayout() {
        mActivity.setContentView(mIncognitoNtp.getView());
        IncognitoDescriptionView descriptionView =
                mIncognitoNtp.getView().findViewById(R.id.new_tab_incognito_container);

        float density = mActivity.getResources().getDisplayMetrics().density;
        int wideWidthPx = Math.round(800 * density);
        int heightPx = Math.round(800 * density);
        descriptionView.measure(
                MeasureSpec.makeMeasureSpec(wideWidthPx, MeasureSpec.EXACTLY),
                MeasureSpec.makeMeasureSpec(heightPx, MeasureSpec.EXACTLY));
        descriptionView.layout(/* l= */ 0, /* t= */ 0, wideWidthPx, heightPx);

        TextViewWithClickableSpans subtitle =
                descriptionView.findViewById(R.id.new_tab_incognito_subtitle);
        float[] coords = getClickableSpanCenterCoordinates(subtitle);
        MotionEvent event = createSecondaryMouseClickEvent(coords[0], coords[1]);

        assertTrue(
                "Secondary mouse click (right-click) on Learn More in wide layout subtitle should"
                        + " show a context menu.",
                subtitle.onGenericMotionEvent(event));
        event.recycle();
    }

    @Test
    public void testContextClickTrackingProtectionLink() {
        mActivity.setContentView(mIncognitoNtp.getView());
        IncognitoDescriptionView descriptionView =
                mIncognitoNtp.getView().findViewById(R.id.new_tab_incognito_container);

        float density = mActivity.getResources().getDisplayMetrics().density;
        int narrowWidthPx = Math.round(580 * density);
        descriptionView.measure(
                MeasureSpec.makeMeasureSpec(narrowWidthPx, MeasureSpec.EXACTLY),
                MeasureSpec.makeMeasureSpec(/* size= */ 0, MeasureSpec.UNSPECIFIED));
        descriptionView.layout(
                /* l= */ 0,
                /* t= */ 0,
                descriptionView.getMeasuredWidth(),
                descriptionView.getMeasuredHeight());

        TextViewWithClickableSpans trackingProtectionDescription =
                descriptionView.findViewById(R.id.tracking_protection_card_description);
        float[] coords = getClickableSpanCenterCoordinates(trackingProtectionDescription);
        MotionEvent event = createSecondaryMouseClickEvent(coords[0], coords[1]);

        assertTrue(
                "Secondary mouse click (right-click) on Tracking Protection third-party cookies"
                        + " link should show a context menu.",
                trackingProtectionDescription.onGenericMotionEvent(event));
        event.recycle();
    }

    @Test
    public void testScrollViewFocusabilityAndTapRequestsFocus() {
        FrameLayout container = new FrameLayout(mActivity);
        View otherView = new View(mActivity);
        otherView.setFocusableInTouchMode(true);
        container.addView(otherView);
        container.addView(mIncognitoNtp.getView());
        mActivity.setContentView(container);

        ScrollView scrollView = mIncognitoNtp.mIncognitoNewTabPageView.getScrollView();
        assertTrue(scrollView.isFocusable());
        assertTrue(scrollView.isFocusableInTouchMode());
        assertFalse(scrollView.getDefaultFocusHighlightEnabled());

        otherView.requestFocus();
        assertTrue(otherView.isFocused());
        assertFalse(scrollView.isFocused());

        long downTime = SystemClock.uptimeMillis();
        MotionEvent downEvent =
                MotionEvent.obtain(
                        /* downTime= */ downTime,
                        /* eventTime= */ downTime,
                        MotionEvent.ACTION_DOWN,
                        /* x= */ 100f,
                        /* y= */ 100f,
                        /* metaState= */ 0);
        MotionEvent upEvent =
                MotionEvent.obtain(
                        /* downTime= */ downTime,
                        /* eventTime= */ downTime + 10,
                        MotionEvent.ACTION_UP,
                        /* x= */ 100f,
                        /* y= */ 100f,
                        /* metaState= */ 0);
        scrollView.dispatchTouchEvent(downEvent);
        scrollView.dispatchTouchEvent(upEvent);

        assertTrue(scrollView.isFocused());
        assertTrue(mIncognitoNtp.getView().hasFocus());
        assertFalse(otherView.isFocused());
        downEvent.recycle();
        upEvent.recycle();
    }

    @Test
    @EnableFeatures({
        PreloadingFeatureMap.PREWARM,
        PreloadingFeatureMap.PREWARM_PAGE_LOAD_AND_TAB_SWITCH_AFTER_PAINT_TRIGGER
    })
    @DisableFeatures(PreloadingFeatureMap.PREWARM_ZERO_SUGGEST_TRIGGER)
    public void testPrewarmTriggeredOnFirstDrawAndTabSwitch() {
        AndroidPrerenderManager.Natives prerenderManagerJniMock =
                mock(AndroidPrerenderManager.Natives.class);
        AndroidPrerenderManagerJni.setInstanceForTesting(prerenderManagerJniMock);
        WebContents webContents = mock(WebContents.class);
        doReturn(webContents).when(mTab).getWebContents();

        IncognitoNewTabPage incognitoNtp = createPageWithRealManager();
        TabObserver tabObserver = captureLatestTabObserver();

        verify(prerenderManagerJniMock, never()).startPrewarm(any());

        // Attaching the view triggers onLoadingComplete(); dispatching draw triggers first draw.
        mActivity.setContentView(incognitoNtp.getView());
        incognitoNtp.getView().getViewTreeObserver().dispatchOnDraw();
        assertTrue(incognitoNtp.isLoadedForTests());
        verify(prerenderManagerJniMock, times(1)).startPrewarm(webContents);

        // Switching to the tab triggers prewarm again.
        tabObserver.onShown(mTab, TabSelectionType.FROM_USER);
        verify(prerenderManagerJniMock, times(2)).startPrewarm(webContents);

        // Null WebContents skips prewarm gracefully.
        doReturn(null).when(mTab).getWebContents();
        tabObserver.onShown(mTab, TabSelectionType.FROM_USER);
        verify(prerenderManagerJniMock, times(2)).startPrewarm(any());

        // Destroying the page removes the tab observer.
        mActivity.setContentView(new View(mActivity));
        incognitoNtp.destroy();
        verify(mTab).removeObserver(tabObserver);
    }

    @Test
    @EnableFeatures(PreloadingFeatureMap.PREWARM)
    @DisableFeatures({
        PreloadingFeatureMap.PREWARM_ZERO_SUGGEST_TRIGGER,
        PreloadingFeatureMap.PREWARM_PAGE_LOAD_AND_TAB_SWITCH_AFTER_PAINT_TRIGGER
    })
    public void testPrewarmNotTriggeredWhenDisabled() {
        AndroidPrerenderManager.Natives prerenderManagerJniMock =
                mock(AndroidPrerenderManager.Natives.class);
        AndroidPrerenderManagerJni.setInstanceForTesting(prerenderManagerJniMock);
        doReturn(mock(WebContents.class)).when(mTab).getWebContents();

        IncognitoNewTabPage incognitoNtp = createPageWithRealManager();

        mActivity.setContentView(incognitoNtp.getView());
        incognitoNtp.getView().getViewTreeObserver().dispatchOnDraw();
        assertTrue(incognitoNtp.isLoadedForTests());
        verify(prerenderManagerJniMock, never()).startPrewarm(any());
    }

    @Test
    public void testRecordShownAndTimeSpentOnLifecycle() {
        IncognitoNewTabPage incognitoNtp = createPageWithRealManager();
        TabObserver tabObserver = captureLatestTabObserver();

        // Showing before loading completes does not record a show.
        tabObserver.onShown(mTab, TabSelectionType.FROM_USER);
        assertEquals(0, mUserActionTester.getActionCount("MobileIncognitoNTPShown"));

        // Attaching the visible view triggers onLoadingComplete() and records the first show.
        mActivity.setContentView(incognitoNtp.getView());
        assertEquals(1, mUserActionTester.getActionCount("MobileIncognitoNTPShown"));
        assertEquals(0, mUserActionTester.getActionCount("MobileNTPShown"));

        mFakeTimeTestRule.advanceMillis(5000);
        HistogramWatcher firstHideWatcher =
                HistogramWatcher.newSingleRecordWatcher("NewTabPage.Incognito.TimeSpent", 5000);
        tabObserver.onHidden(mTab, TabHidingType.CHANGED_TABS);
        firstHideWatcher.assertExpected();

        // Switching back increments the show count once; duplicate onShown is ignored.
        tabObserver.onShown(mTab, TabSelectionType.FROM_USER);
        assertEquals(2, mUserActionTester.getActionCount("MobileIncognitoNTPShown"));
        tabObserver.onShown(mTab, TabSelectionType.FROM_USER);
        assertEquals(2, mUserActionTester.getActionCount("MobileIncognitoNTPShown"));

        mFakeTimeTestRule.advanceMillis(2000);
        HistogramWatcher destroyWatcher =
                HistogramWatcher.newSingleRecordWatcher("NewTabPage.Incognito.TimeSpent", 2000);
        mActivity.setContentView(new View(mActivity));
        incognitoNtp.destroy();
        destroyWatcher.assertExpected();
    }

    @Test
    public void testRecordShownDeferredWhenLoadedWhileHidden() {
        doReturn(true).when(mTab).isHidden();
        IncognitoNewTabPage incognitoNtp = createPageWithRealManager();
        TabObserver tabObserver = captureLatestTabObserver();

        HistogramWatcher initialHiddenWatcher =
                HistogramWatcher.newBuilder()
                        .expectNoRecords("NewTabPage.Incognito.TimeSpent")
                        .build();
        mActivity.setContentView(incognitoNtp.getView());
        assertTrue(incognitoNtp.isLoadedForTests());
        assertEquals(0, mUserActionTester.getActionCount("MobileIncognitoNTPShown"));
        initialHiddenWatcher.assertExpected();

        doReturn(false).when(mTab).isHidden();
        tabObserver.onShown(mTab, TabSelectionType.FROM_USER);
        assertEquals(1, mUserActionTester.getActionCount("MobileIncognitoNTPShown"));

        mFakeTimeTestRule.advanceMillis(3000);
        HistogramWatcher hideWatcher =
                HistogramWatcher.newSingleRecordWatcher("NewTabPage.Incognito.TimeSpent", 3000);
        tabObserver.onHidden(mTab, TabHidingType.CHANGED_TABS);
        hideWatcher.assertExpected();

        // Destroying after hiding does not double-record.
        HistogramWatcher destroyAfterHideWatcher =
                HistogramWatcher.newBuilder()
                        .expectNoRecords("NewTabPage.Incognito.TimeSpent")
                        .build();
        mActivity.setContentView(new View(mActivity));
        incognitoNtp.destroy();
        destroyAfterHideWatcher.assertExpected();
    }

    private IncognitoNewTabPage createPageWithRealManager() {
        IncognitoNewTabPage.setIncognitoNtpManagerForTesting(null);
        return new IncognitoNewTabPage(
                mActivity, mHost, mProfile, mTabModelSelector, mTab, mEdgeToEdgeSupplier);
    }

    private TabObserver captureLatestTabObserver() {
        verify(mTab, atLeastOnce()).addObserver(mTabObserverCaptor.capture());
        return mTabObserverCaptor.getValue();
    }

    private static MotionEvent createSecondaryMouseClickEvent(float x, float y) {
        MotionEvent.PointerProperties props = new MotionEvent.PointerProperties();
        props.id = 0;
        props.toolType = MotionEvent.TOOL_TYPE_MOUSE;

        MotionEvent.PointerCoords coords = new MotionEvent.PointerCoords();
        coords.x = x;
        coords.y = y;

        return MotionEvent.obtain(
                /* downTime= */ 0,
                /* eventTime= */ 0,
                MotionEvent.ACTION_BUTTON_PRESS,
                /* pointerCount= */ 1,
                new MotionEvent.PointerProperties[] {props},
                new MotionEvent.PointerCoords[] {coords},
                /* metaState= */ 0,
                MotionEvent.BUTTON_SECONDARY,
                /* xPrecision= */ 1f,
                /* yPrecision= */ 1f,
                /* deviceId= */ 0,
                /* edgeFlags= */ 0,
                InputDevice.SOURCE_MOUSE,
                /* flags= */ 0);
    }

    private static float[] getClickableSpanCenterCoordinates(TextView view) {
        Spanned text = (Spanned) view.getText();
        ClickableSpan[] spans =
                text.getSpans(/* queryStart= */ 0, text.length(), ClickableSpan.class);
        assertTrue("Expected at least one ClickableSpan in view.", spans.length > 0);
        int spanStart = text.getSpanStart(spans[0]);
        int spanEnd = text.getSpanEnd(spans[0]);

        Layout layout = view.getLayout();
        int line = layout.getLineForOffset(spanStart);
        float endX =
                spanEnd >= layout.getLineEnd(line)
                        ? layout.getLineRight(line)
                        : layout.getPrimaryHorizontal(spanEnd);
        float x =
                (layout.getPrimaryHorizontal(spanStart) + endX) / 2f
                        + view.getTotalPaddingLeft()
                        - view.getScrollX();
        float y =
                (layout.getLineTop(line) + layout.getLineBottom(line)) / 2f
                        + view.getTotalPaddingTop()
                        - view.getScrollY();
        return new float[] {x, y};
    }
}
