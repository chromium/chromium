// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.gesturenav;

import static org.chromium.chrome.browser.url_constants.UrlConstantResolver.getOriginalNativeHistoryUrl;
import static org.chromium.chrome.browser.url_constants.UrlConstantResolver.getOriginalNativeNtpUrl;

import android.graphics.Bitmap;
import android.view.KeyEvent;
import android.view.View;
import android.view.ViewGroup.MarginLayoutParams;
import android.widget.ListView;

import androidx.test.filters.MediumTest;
import androidx.test.filters.SmallTest;

import org.hamcrest.Matchers;
import org.junit.Assert;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;

import org.chromium.base.ThreadUtils;
import org.chromium.base.test.util.Batch;
import org.chromium.base.test.util.Criteria;
import org.chromium.base.test.util.CriteriaHelper;
import org.chromium.base.test.util.RequiresRestart;
import org.chromium.base.test.util.Restriction;
import org.chromium.base.test.util.UrlUtils;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.ChromeTabbedActivity;
import org.chromium.chrome.browser.gesturenav.NavigationSheetMediator.ItemProperties;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileManager;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tabbed_mode.TabbedRootUiCoordinator;
import org.chromium.chrome.browser.ui.RootUiCoordinator;
import org.chromium.chrome.test.ChromeJUnit4ClassRunner;
import org.chromium.chrome.test.transit.ChromeTransitTestRules;
import org.chromium.chrome.test.transit.FreshCtaTransitTestRule;
import org.chromium.chrome.test.transit.page.WebPageStation;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController;
import org.chromium.content_public.browser.NavigationController;
import org.chromium.content_public.browser.NavigationEntry;
import org.chromium.content_public.browser.NavigationHistory;
import org.chromium.content_public.browser.test.mock.MockNavigationController;
import org.chromium.ui.base.DeviceFormFactor;
import org.chromium.ui.modelutil.MVCListAdapter.ListItem;
import org.chromium.ui.util.AttrUtils;
import org.chromium.url.GURL;

import java.util.concurrent.ExecutionException;

/** Tests for the gesture navigation sheet. */
@RunWith(ChromeJUnit4ClassRunner.class)
@Batch(Batch.PER_CLASS)
public class NavigationSheetTest {
    @Rule
    public FreshCtaTransitTestRule mActivityTestRule =
            ChromeTransitTestRules.freshChromeTabbedActivityRule();

    private static final int INVALID_NAVIGATION_INDEX = -1;
    private static final int NAVIGATION_INDEX_1 = 1;
    private static final int NAVIGATION_INDEX_2 = 5;
    private static final int NAVIGATION_INDEX_3 = 9;
    private static final int FULL_HISTORY_ENTRY_INDEX = 13;

    private BottomSheetController mBottomSheetController;
    private WebPageStation mPage;

    @Before
    public void setUp() throws Exception {
        mPage = mActivityTestRule.startOnBlankPage();
        mBottomSheetController =
                mActivityTestRule
                        .getActivity()
                        .getRootUiCoordinatorForTesting()
                        .getBottomSheetController();
    }

    private static class TestNavigationEntry extends NavigationEntry {
        public TestNavigationEntry(
                int index,
                GURL url,
                GURL virtualUrl,
                GURL originalUrl,
                String title,
                Bitmap favicon,
                int transition,
                long timestamp) {
            super(
                    index,
                    url,
                    virtualUrl,
                    originalUrl,
                    title,
                    favicon,
                    transition,
                    timestamp,
                    /* isInitialEntry= */ false);
        }
    }

    private static class TestNavigationController extends MockNavigationController {
        private final NavigationHistory mHistory;
        private int mNavigatedIndex = INVALID_NAVIGATION_INDEX;

        public TestNavigationController() {
            mHistory = new NavigationHistory();
            mHistory.addEntry(
                    new TestNavigationEntry(
                            NAVIGATION_INDEX_1,
                            new GURL("about:blank"),
                            GURL.emptyGURL(),
                            GURL.emptyGURL(),
                            "About Blank",
                            null,
                            0,
                            0));
            mHistory.addEntry(
                    new TestNavigationEntry(
                            NAVIGATION_INDEX_2,
                            new GURL(UrlUtils.encodeHtmlDataUri("<html>1</html>")),
                            GURL.emptyGURL(),
                            GURL.emptyGURL(),
                            null,
                            null,
                            0,
                            0));
            mHistory.addEntry(
                    new TestNavigationEntry(
                            NAVIGATION_INDEX_3,
                            new GURL(getOriginalNativeNtpUrl()),
                            GURL.emptyGURL(),
                            GURL.emptyGURL(),
                            null,
                            null,
                            0,
                            0));
        }

        @Override
        public NavigationHistory getDirectedNavigationHistory(boolean isForward, int itemLimit) {
            return mHistory;
        }

        @Override
        public void goToNavigationIndex(int index) {
            mNavigatedIndex = index;
        }
    }

    private class TestSheetDelegate implements NavigationSheet.Delegate {
        private static final int MAXIMUM_HISTORY_ITEMS = 8;

        private final NavigationController mNavigationController;

        public TestSheetDelegate(NavigationController controller) {
            mNavigationController = controller;
        }

        @Override
        public NavigationHistory getHistory(boolean forward, boolean isOffTheRecord) {
            NavigationHistory history =
                    mNavigationController.getDirectedNavigationHistory(
                            forward, MAXIMUM_HISTORY_ITEMS);
            if (!isOffTheRecord) {
                history.addEntry(
                        new NavigationEntry(
                                FULL_HISTORY_ENTRY_INDEX,
                                new GURL(getOriginalNativeHistoryUrl()),
                                GURL.emptyGURL(),
                                GURL.emptyGURL(),
                                mActivityTestRule
                                        .getActivity()
                                        .getResources()
                                        .getString(R.string.show_full_history),
                                null,
                                0,
                                0,
                                /* isInitialEntry= */ false));
            }
            return history;
        }

        @Override
        public void navigateToIndex(int index) {
            mNavigationController.goToNavigationIndex(index);
        }
    }

    private NavigationSheet getNavigationSheet() {
        RootUiCoordinator coordinator =
                mActivityTestRule.getActivity().getRootUiCoordinatorForTesting();
        return ((TabbedRootUiCoordinator) coordinator).getNavigationSheetForTesting();
    }

    @Test
    @MediumTest
    public void testFaviconFetching() throws ExecutionException {
        TestNavigationController controller = new TestNavigationController();
        NavigationSheetCoordinator sheet =
                (NavigationSheetCoordinator) showPopup(controller, false);
        ListView listview = sheet.getContentView().findViewById(R.id.navigation_entries);

        CriteriaHelper.pollUiThread(
                () -> {
                    for (int i = 0; i < controller.mHistory.getEntryCount(); i++) {
                        ListItem item = (ListItem) listview.getAdapter().getItem(i);
                        Criteria.checkThat(
                                i + "th element",
                                item.model.get(ItemProperties.ICON),
                                Matchers.notNullValue());
                    }
                });
    }

    @Test
    @SmallTest
    public void testItemSelection() throws ExecutionException {
        TestNavigationController controller = new TestNavigationController();
        NavigationSheetCoordinator sheet =
                (NavigationSheetCoordinator) showPopup(controller, false);
        ListView listview = sheet.getContentView().findViewById(R.id.navigation_entries);

        CriteriaHelper.pollUiThread(() -> listview.getChildCount() >= 2);
        Assert.assertEquals(INVALID_NAVIGATION_INDEX, controller.mNavigatedIndex);

        ThreadUtils.runOnUiThreadBlocking(() -> listview.getChildAt(1).callOnClick());

        CriteriaHelper.pollUiThread(sheet::isHidden);
        CriteriaHelper.pollUiThread(
                () -> {
                    Criteria.checkThat(controller.mNavigatedIndex, Matchers.is(NAVIGATION_INDEX_2));
                });
    }

    @Test
    @MediumTest
    @Restriction(DeviceFormFactor.PHONE)
    public void testLongPressBackTriggering() {
        KeyEvent event = new KeyEvent(KeyEvent.ACTION_DOWN, KeyEvent.KEYCODE_BACK);
        ChromeTabbedActivity activity = mActivityTestRule.getActivity();
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    activity.onKeyDown(KeyEvent.KEYCODE_BACK, event);
                });
        CriteriaHelper.pollUiThread(activity::hasPendingNavigationRunnableForTesting);

        // Wait for the long press timeout to trigger and show the navigation popup.
        CriteriaHelper.pollUiThread(() -> getNavigationSheet() != null);
    }

    @Test
    @MediumTest
    @Restriction(DeviceFormFactor.PHONE)
    @RequiresRestart
    public void testLongPressBackAfterActivityDestroy() {
        KeyEvent event = new KeyEvent(KeyEvent.ACTION_DOWN, KeyEvent.KEYCODE_BACK);
        ChromeTabbedActivity activity = mActivityTestRule.getActivity();
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    activity.onKeyDown(KeyEvent.KEYCODE_BACK, event);
                    // Simulate the Activity destruction after a runnable to display navigation
                    // sheet gets delay-posted.
                    activity.getRootUiCoordinatorForTesting().destroyActivityForTesting();
                });
        // Test should finish without crash.
    }

    @Test
    @SmallTest
    @Restriction(DeviceFormFactor.PHONE)
    public void testLongPressBackTriggering_Cancellation() throws ExecutionException {
        ChromeTabbedActivity activity = mActivityTestRule.getActivity();
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    KeyEvent event = new KeyEvent(KeyEvent.ACTION_DOWN, KeyEvent.KEYCODE_BACK);
                    activity.onKeyDown(KeyEvent.KEYCODE_BACK, event);
                });
        CriteriaHelper.pollUiThread(activity::hasPendingNavigationRunnableForTesting);
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    KeyEvent event = new KeyEvent(KeyEvent.ACTION_UP, KeyEvent.KEYCODE_BACK);
                    activity.onKeyUp(KeyEvent.KEYCODE_BACK, event);
                });
        CriteriaHelper.pollUiThread(() -> !activity.hasPendingNavigationRunnableForTesting());

        // Ensure no navigation popup is showing.
        Assert.assertNull(ThreadUtils.runOnUiThreadBlocking(this::getNavigationSheet));
    }

    @Test
    @MediumTest
    public void testFieldsForOffTheRecordProfile() throws ExecutionException {
        TestNavigationController controller = new TestNavigationController();
        NavigationSheetCoordinator sheet = (NavigationSheetCoordinator) showPopup(controller, true);
        ListView listview = sheet.getContentView().findViewById(R.id.navigation_entries);

        CriteriaHelper.pollUiThread(
                () -> {
                    boolean doesNewIncognitoTabItemPresent = false;
                    boolean doesShowFullHistoryItemPresent = false;
                    for (int i = 0; i < controller.mHistory.getEntryCount(); i++) {
                        ListItem item = (ListItem) listview.getAdapter().getItem(i);
                        String label = item.model.get(ItemProperties.LABEL);
                        String incognitoNtpText =
                                mActivityTestRule
                                        .getActivity()
                                        .getResources()
                                        .getString(R.string.menu_new_incognito_tab);
                        String fullHistoryText =
                                mActivityTestRule
                                        .getActivity()
                                        .getResources()
                                        .getString(R.string.show_full_history);
                        if (label.equals(incognitoNtpText)) {
                            doesNewIncognitoTabItemPresent = true;
                        } else if (label.equals(fullHistoryText)) {
                            doesShowFullHistoryItemPresent = true;
                        }
                    }
                    Assert.assertTrue(doesNewIncognitoTabItemPresent);
                    Assert.assertFalse(doesShowFullHistoryItemPresent);
                });
    }

    @Test
    @MediumTest
    public void testFieldsForRegularProfile() throws ExecutionException {
        TestNavigationController controller = new TestNavigationController();
        NavigationSheetCoordinator sheet =
                (NavigationSheetCoordinator) showPopup(controller, false);
        ListView listview = sheet.getContentView().findViewById(R.id.navigation_entries);

        CriteriaHelper.pollUiThread(
                () -> {
                    boolean doesNewTabItemPresent = false;
                    boolean doesShowFullHistoryItemPresent = false;
                    for (int i = 0; i < controller.mHistory.getEntryCount(); i++) {
                        ListItem item = (ListItem) listview.getAdapter().getItem(i);
                        String label = item.model.get(ItemProperties.LABEL);
                        String regularNtpText =
                                mActivityTestRule
                                        .getActivity()
                                        .getResources()
                                        .getString(R.string.menu_new_tab);
                        String fullHistoryText =
                                mActivityTestRule
                                        .getActivity()
                                        .getResources()
                                        .getString(R.string.show_full_history);
                        if (label.equals(regularNtpText)) {
                            doesNewTabItemPresent = true;
                        } else if (label.equals(fullHistoryText)) {
                            doesShowFullHistoryItemPresent = true;
                        }
                    }
                    Assert.assertTrue(doesNewTabItemPresent);
                    Assert.assertTrue(doesShowFullHistoryItemPresent);
                });
    }

    @Test
    @MediumTest
    public void testBuiltInHandlebar() throws ExecutionException {
        TestNavigationController controller = new TestNavigationController();
        NavigationSheetCoordinator sheet =
                (NavigationSheetCoordinator) showPopup(controller, false);

        CriteriaHelper.pollUiThread(
                () -> {
                    Criteria.checkThat(
                            mBottomSheetController.getSheetState(),
                            Matchers.is(BottomSheetController.SheetState.FULL));
                });

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    Assert.assertTrue(sheet.showHandlebar());
                    Assert.assertNull(sheet.getToolbarView());

                    ChromeTabbedActivity activity = mActivityTestRule.getActivity();
                    View bottomSheet = activity.findViewById(R.id.bottom_sheet);
                    View handlebar = bottomSheet.findViewById(R.id.handlebar);
                    Assert.assertNotNull(handlebar);
                    Assert.assertEquals(View.VISIBLE, handlebar.getVisibility());
                    int handlebarHeight = handlebar.getMeasuredHeight();
                    Assert.assertTrue(handlebarHeight > 0);

                    View contentContainer = bottomSheet.findViewById(R.id.bottom_sheet_content);
                    MarginLayoutParams params =
                            (MarginLayoutParams) contentContainer.getLayoutParams();
                    Assert.assertEquals(handlebarHeight, params.topMargin);

                    ListView listview =
                            sheet.getContentView().findViewById(R.id.navigation_entries);
                    int topPadding =
                            activity.getResources()
                                    .getDimensionPixelSize(
                                            R.dimen.navigation_sheet_content_top_padding);
                    int bottomPadding =
                            activity.getResources()
                                    .getDimensionPixelSize(
                                            R.dimen.navigation_sheet_content_bottom_padding);
                    Assert.assertEquals(topPadding, listview.getPaddingTop());

                    int itemHeight =
                            AttrUtils.getDimensionPixelSize(activity, R.attr.listItemHeightLarge);
                    int parentHeight =
                            activity.getActivityTabProvider().get().getContentView().getHeight();
                    int entryCount = listview.getAdapter().getCount();
                    float expectedFullRatio =
                            Math.min(
                                            parentHeight,
                                            entryCount * itemHeight
                                                    + topPadding
                                                    + bottomPadding
                                                    + handlebarHeight)
                                    / (float) parentHeight;
                    Assert.assertEquals(expectedFullRatio, sheet.getFullHeightRatio(), 0.001f);
                });
    }

    private NavigationSheet showPopup(NavigationController controller, boolean isOffTheRecord)
            throws ExecutionException {
        return ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    Tab tab = mActivityTestRule.getActivity().getActivityTabProvider().get();
                    Profile profile = ProfileManager.getLastUsedRegularProfile();
                    if (isOffTheRecord) {
                        profile = profile.getPrimaryOtrProfile(true);
                    }
                    NavigationSheet navigationSheet =
                            NavigationSheet.create(
                                    tab.getContentView(),
                                    mActivityTestRule.getActivity(),
                                    () -> mBottomSheetController,
                                    profile);
                    navigationSheet.setDelegate(new TestSheetDelegate(controller));
                    navigationSheet.startAndExpand(false, false);
                    return navigationSheet;
                });
    }
}
