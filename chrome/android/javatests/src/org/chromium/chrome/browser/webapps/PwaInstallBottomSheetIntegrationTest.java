// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.webapps;

import static androidx.test.espresso.Espresso.onView;
import static androidx.test.espresso.assertion.ViewAssertions.matches;
import static androidx.test.espresso.matcher.ViewMatchers.isDisplayed;
import static androidx.test.espresso.matcher.ViewMatchers.withId;
import static androidx.test.espresso.matcher.ViewMatchers.withText;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;

import static org.chromium.base.ThreadUtils.runOnUiThreadBlocking;

import android.graphics.Bitmap;
import android.graphics.Color;
import android.view.View;

import androidx.core.widget.NestedScrollView;
import androidx.test.filters.SmallTest;

import org.jni_zero.JniUniquePtr;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;

import org.chromium.base.test.util.Batch;
import org.chromium.base.test.util.Feature;
import org.chromium.chrome.test.ChromeJUnit4ClassRunner;
import org.chromium.chrome.test.transit.ChromeTransitTestRules;
import org.chromium.chrome.test.transit.FreshCtaTransitTestRule;
import org.chromium.chrome.test.transit.page.WebPageStation;
import org.chromium.chrome.test.transit.ui.BottomSheetFacility;
import org.chromium.chrome.test.transit.ui.BottomSheetStateCondition;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetContent;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController.SheetState;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController.StateChangeReason;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetControllerProvider;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetTestSupport;
import org.chromium.components.webapps.R;
import org.chromium.components.webapps.bottomsheet.PwaBottomSheetController;
import org.chromium.components.webapps.bottomsheet.PwaBottomSheetControllerJni;
import org.chromium.components.webapps.bottomsheet.PwaBottomSheetControllerProvider;
import org.chromium.content_public.browser.WebContents;

import java.util.concurrent.atomic.AtomicInteger;

/** Integration tests for PWA Install bottom sheet UI and vertical scroll offset. */
@RunWith(ChromeJUnit4ClassRunner.class)
@Batch(Batch.PER_CLASS)
public class PwaInstallBottomSheetIntegrationTest {
    @Rule
    public final FreshCtaTransitTestRule mActivityTestRule =
            ChromeTransitTestRules.freshChromeTabbedActivityRule();

    @Rule public final MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private PwaBottomSheetController.Natives mNativeMock;

    private WebPageStation mPage;
    private BottomSheetController mBottomSheetController;
    private BottomSheetTestSupport mBottomSheetTestSupport;

    @Before
    public void setUp() {
        PwaBottomSheetControllerJni.setInstanceForTesting(mNativeMock);
        mPage = mActivityTestRule.startOnBlankPage();
        runOnUiThreadBlocking(
                () -> {
                    mBottomSheetController =
                            BottomSheetControllerProvider.from(
                                    mPage.getActivity().getWindowAndroid());
                    mBottomSheetTestSupport = new BottomSheetTestSupport(mBottomSheetController);
                });
    }

    private BottomSheetFacility<WebPageStation> showPwaInstallBottomSheet() {
        return mPage.runOnUiThreadTo(
                        () -> {
                            PwaBottomSheetController controller =
                                    PwaBottomSheetControllerProvider.from(
                                            mPage.getActivity().getWindowAndroid());
                            assertNotNull(controller);

                            Bitmap icon = Bitmap.createBitmap(48, 48, Bitmap.Config.ARGB_8888);
                            icon.eraseColor(Color.BLUE);

                            controller.requestBottomSheetInstaller(
                                    JniUniquePtr.createForTesting(1L),
                                    mPage.getActivity().getWindowAndroid(),
                                    mPage.webContentsElement.value(),
                                    icon,
                                    /* isAdaptiveIcon= */ false,
                                    "Test App",
                                    "https://example.com",
                                    "A test app description.");
                        })
                .enterFacility(new BottomSheetFacility<>(SheetState.PEEK));
    }

    private int suppressBottomSheet() {
        AtomicInteger suppressionToken = new AtomicInteger();
        mPage.runOnUiThreadTo(
                        () ->
                                suppressionToken.set(
                                        mBottomSheetTestSupport.suppressSheet(
                                                StateChangeReason.NONE)))
                .waitFor(BottomSheetStateCondition.forHidden(mPage.getActivityElement()));
        return suppressionToken.get();
    }

    private void unsuppressBottomSheet(int suppressionToken) {
        mPage.runOnUiThreadTo(() -> mBottomSheetTestSupport.unsuppressSheet(suppressionToken))
                .waitFor(
                        BottomSheetStateCondition.forStates(
                                mPage.getActivityElement(), SheetState.PEEK));
    }

    @Test
    @SmallTest
    @Feature({"Webapps"})
    public void testSheetShownAndElementsVisible() {
        showPwaInstallBottomSheet();

        onView(withText("Test App")).check(matches(isDisplayed()));
        onView(withText("https://example.com")).check(matches(isDisplayed()));
        onView(withId(R.id.button_install)).check(matches(isDisplayed()));
        onView(withId(org.chromium.components.browser_ui.bottomsheet.R.id.handlebar))
                .check(matches(isDisplayed()));
    }

    @Test
    @SmallTest
    @Feature({"Webapps"})
    public void testVerticalScrollOffset() {
        showPwaInstallBottomSheet();

        BottomSheetContent content =
                runOnUiThreadBlocking(() -> mBottomSheetController.getCurrentSheetContent());
        assertNotNull(content);

        // Initially, the vertical scroll offset should be 0.
        assertEquals(0, getVerticalScrollOffset(content));

        NestedScrollView scrollView = content.getContentView().findViewById(R.id.scroll_view);
        assertNotNull(scrollView);

        // Lock the NestedScrollView height before adding padding so wrap_content does not expand
        // the view height on Tablet/Desktop layout passes and clamp scrollY back to 0.
        runOnUiThreadBlocking(
                () -> {
                    scrollView.getLayoutParams().height = scrollView.getMeasuredHeight();
                    scrollView.setPadding(0, 0, 0, 500);
                    scrollView.setScrollY(50);
                });
        assertEquals(50, getVerticalScrollOffset(content));

        // Scroll back to top.
        runOnUiThreadBlocking(() -> scrollView.setScrollY(0));
        assertEquals(0, getVerticalScrollOffset(content));
    }

    @Test
    @SmallTest
    @Feature({"Webapps"})
    public void testContentPriorityAndBasicProperties() {
        showPwaInstallBottomSheet();

        BottomSheetContent content = mBottomSheetController.getCurrentSheetContent();
        assertNotNull(content);

        assertTrue(content.swipeToDismissEnabled());
        assertTrue(content.showHandlebar());
        assertEquals(
                R.string.pwa_install_bottom_sheet_accessibility,
                content.getSheetFullHeightAccessibilityStringId());
    }

    @Test
    @SmallTest
    @Feature({"Webapps"})
    public void testSuppressAndUnsuppressSheet_keepsOwnershipAndHandlesInstallClick() {
        BottomSheetFacility<WebPageStation> bottomSheet = showPwaInstallBottomSheet();
        WebContents webContents = mPage.webContentsElement.value();

        int suppressionToken = suppressBottomSheet();
        unsuppressBottomSheet(suppressionToken);

        onView(withId(R.id.button_install)).check(matches(isDisplayed()));
        // Trigger the click directly on the button rather than injecting window-level touch
        // coordinates via Espresso's click(), which can flake when BottomControlsStacker delivers
        // the initial bottom margin asynchronously while the peeking sheet is still shifting above
        // the bottom bar.
        bottomSheet
                .runOnUiThreadTo(
                        () -> {
                            BottomSheetContent content =
                                    mBottomSheetController.getCurrentSheetContent();
                            assertNotNull(content);
                            View installButton =
                                    content.getContentView().findViewById(R.id.button_install);
                            assertNotNull(installButton);
                            assertTrue(installButton.performClick());
                        })
                .exitFacility();

        verify(mNativeMock, times(1)).onAddToHomescreen(any(), eq(webContents));
        assertNull(runOnUiThreadBlocking(mBottomSheetController::getCurrentSheetContent));
    }

    @Test
    @SmallTest
    @Feature({"Webapps"})
    public void testNavigationAfterSuppressionRoundTrip_dismissesSheet() {
        BottomSheetFacility<WebPageStation> bottomSheet = showPwaInstallBottomSheet();

        int suppressionToken = suppressBottomSheet();
        unsuppressBottomSheet(suppressionToken);

        onView(withText("Test App")).check(matches(isDisplayed()));

        // Commit a same-document navigation in the primary main frame (which does not trigger
        // onPageLoadStarted) to verify the sheet's WebContentsObserver remains registered after
        // suppression and dismisses the sheet.
        mPage.runJsTo("window.location.hash = '#navigated';").exitFacility(bottomSheet);
        assertNull(runOnUiThreadBlocking(mBottomSheetController::getCurrentSheetContent));
    }

    private static int getVerticalScrollOffset(BottomSheetContent content) {
        return runOnUiThreadBlocking(content::getVerticalScrollOffset);
    }
}
