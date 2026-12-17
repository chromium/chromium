// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.recent_tabs;

import static androidx.test.espresso.Espresso.onView;
import static androidx.test.espresso.action.ViewActions.click;
import static androidx.test.espresso.action.ViewActions.longClick;
import static androidx.test.espresso.assertion.ViewAssertions.matches;
import static androidx.test.espresso.matcher.ViewMatchers.isDisplayed;
import static androidx.test.espresso.matcher.ViewMatchers.withId;
import static androidx.test.espresso.matcher.ViewMatchers.withParent;
import static androidx.test.espresso.matcher.ViewMatchers.withText;

import static org.hamcrest.CoreMatchers.instanceOf;
import static org.hamcrest.CoreMatchers.is;
import static org.hamcrest.MatcherAssert.assertThat;
import static org.hamcrest.core.AllOf.allOf;
import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertNotNull;
import static org.mockito.Mockito.any;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;

import android.content.res.ColorStateList;
import android.content.res.Resources;
import android.graphics.drawable.GradientDrawable;
import android.os.Build.VERSION_CODES;
import android.os.SystemClock;
import android.view.MotionEvent;
import android.view.View;
import android.widget.ImageView;
import android.widget.TextView;

import androidx.annotation.StringRes;
import androidx.test.espresso.UiController;
import androidx.test.espresso.ViewAction;
import androidx.test.filters.LargeTest;
import androidx.test.filters.MediumTest;

import org.hamcrest.Matcher;
import org.hamcrest.Matchers;
import org.junit.After;
import org.junit.AfterClass;
import org.junit.Before;
import org.junit.BeforeClass;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mockito;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;

import org.chromium.base.ThreadUtils;
import org.chromium.base.TimeUtils;
import org.chromium.base.Token;
import org.chromium.base.test.transit.Condition;
import org.chromium.base.test.transit.SimpleConditions;
import org.chromium.base.test.util.Batch;
import org.chromium.base.test.util.Criteria;
import org.chromium.base.test.util.CriteriaHelper;
import org.chromium.base.test.util.DisabledTest;
import org.chromium.base.test.util.Feature;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.test.util.MinAndroidSdkLevel;
import org.chromium.base.test.util.RequiresRestart;
import org.chromium.base.test.util.Restriction;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.ChromeTabbedActivity;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.multiwindow.MultiWindowUtils;
import org.chromium.chrome.browser.preferences.ChromePreferenceKeys;
import org.chromium.chrome.browser.preferences.ChromeSharedPreferences;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.util.AndroidTaskUtils;
import org.chromium.chrome.test.ChromeJUnit4ClassRunner;
import org.chromium.chrome.test.transit.AutoResetCtaTransitTestRule;
import org.chromium.chrome.test.transit.ChromeTransitTestRules;
import org.chromium.chrome.test.transit.ntp.RegularNewTabPageStation;
import org.chromium.chrome.test.transit.page.CtaPageStation;
import org.chromium.chrome.test.transit.page.RecentTabsPageStation;
import org.chromium.chrome.test.transit.page.WebPageStation;
import org.chromium.chrome.test.util.ChromeRenderTestRule;
import org.chromium.chrome.test.util.browser.signin.SigninTestRule;
import org.chromium.chrome.test.util.browser.signin.SigninTestUtil;
import org.chromium.components.embedder_support.util.UrlUtilities;
import org.chromium.components.messages.MessageDispatcher;
import org.chromium.components.messages.MessageDispatcherProvider;
import org.chromium.components.messages.MessageIdentifier;
import org.chromium.components.messages.MessageStateHandler;
import org.chromium.components.messages.MessagesTestHelper;
import org.chromium.components.policy.test.annotations.Policies;
import org.chromium.components.signin.test.util.TestAccounts;
import org.chromium.components.tab_groups.TabGroupColorId;
import org.chromium.components.tab_groups.TabGroupColorPickerUtils;
import org.chromium.components.tab_groups.TabGroupId;
import org.chromium.content_public.common.ContentUrlConstants;
import org.chromium.ui.base.DeviceFormFactor;
import org.chromium.ui.mojom.WindowOpenDisposition;
import org.chromium.ui.test.util.DeviceRestriction;
import org.chromium.ui.widget.Toast;
import org.chromium.ui.widget.ToastManager;
import org.chromium.url.GURL;

import java.util.ArrayList;
import java.util.Arrays;
import java.util.Collections;
import java.util.List;
import java.util.concurrent.ExecutionException;
import java.util.concurrent.TimeUnit;

/** Instrumentation tests for {@link RecentTabsPage}. */
@RunWith(ChromeJUnit4ClassRunner.class)
@Batch(Batch.PER_CLASS)
public class RecentTabsPageTest {
    private static final int COLOR_ID = TabGroupColorId.YELLOW;

    @Rule public final MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Rule
    public AutoResetCtaTransitTestRule mActivityTestRule =
            ChromeTransitTestRules.fastAutoResetCtaActivityRule();

    // FakeAccountInfoService is required to create the ProfileDataCache entry with sync_off badge
    // for Sync promo.
    @Rule public final SigninTestRule mSigninTestRule = new SigninTestRule();

    @Rule
    public final ChromeRenderTestRule mRenderTestRule =
            ChromeRenderTestRule.Builder.withPublicCorpus()
                    .setRevision(14)
                    .setDescription("Vectorize expand_more and expand_less icons")
                    .setBugComponent(ChromeRenderTestRule.Component.UI_BROWSER_MOBILE_RECENT_TABS)
                    .build();

    private static FakeRecentlyClosedTabManager sManager;
    private FakeRecentlyClosedTabManager mManager;
    private ChromeTabbedActivity mActivity;
    private TabModel mTabModel;
    private RecentTabsPage mPage;
    private CtaPageStation mPageStation;

    @BeforeClass
    public static void setUpClass() {
        sManager = Mockito.spy(new FakeRecentlyClosedTabManager());
        RecentlyClosedEntriesManager.setRecentlyClosedTabManagerForTests(sManager);
    }

    @AfterClass
    public static void tearDownClass() {
        RecentlyClosedEntriesManager.setRecentlyClosedTabManagerForTests(null);
        sManager = null;
    }

    @Before
    public void setUp() throws Exception {
        mManager = sManager;
        Mockito.clearInvocations(mManager);
        mManager.clearRecentlyClosedEntries();
        RecentlyClosedEntriesManager.setRecentlyClosedTabManagerForTests(mManager);
        mPageStation = mActivityTestRule.startOnBlankPage();
        mActivity = mPageStation.getActivity();
        mTabModel = mPageStation.getTabModel();
    }

    @After
    public void tearDown() {
        leaveRecentTabsPage();
        ChromeSharedPreferences.getInstance()
                .removeKey(ChromePreferenceKeys.SYNC_PROMO_TOTAL_SHOW_COUNT);
        if (sManager != null) {
            ThreadUtils.runOnUiThreadBlocking(() -> sManager.clearRecentlyClosedEntries());
        }
        if (mActivity != null && mActivity.getRecentlyClosedEntriesManagerForTesting() != null) {
            ThreadUtils.runOnUiThreadBlocking(
                    () ->
                            mActivity
                                    .getRecentlyClosedEntriesManagerForTesting()
                                    .clearRecentlyClosedEntries());
        }
        if (mSigninTestRule.getPrimaryAccount() != null) {
            mSigninTestRule.forceSignOut();
        }
    }

    @Test
    @MediumTest
    @Feature({"RecentTabsPage"})
    public void testRecentlyClosedTabs() throws ExecutionException {
        mPage = loadRecentTabsPage();
        // Set a recently closed tab and confirm a view is rendered for it.
        final RecentlyClosedTab tab =
                new RecentlyClosedTab(
                        0, 0, "Tab Title", new GURL("https://www.example.com/"), null);
        setRecentlyClosedEntries(Collections.singletonList(tab));
        assertEquals(1, mManager.getRecentlyClosedEntries(1).size());
        final String title = tab.getTitle();
        final View view = waitForView(title);

        openContextMenuAndInvokeItem(view, R.string.contextmenu_open_in_new_tab);
        verify(mManager, times(1))
                .openRecentlyClosedTab(mTabModel, tab, WindowOpenDisposition.NEW_BACKGROUND_TAB);

        final int groupIdx = !DeviceFormFactor.isNonMultiDisplayContextOnTablet(mActivity) ? 0 : 1;
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mPage.performChildClickForTesting(groupIdx, 0);
                });
        verify(mManager, times(1))
                .openRecentlyClosedTab(mTabModel, tab, WindowOpenDisposition.CURRENT_TAB);

        // Clear the recently closed tabs with the context menu and confirm the view is gone.
        openContextMenuAndInvokeItem(view, R.string.remove_all);
        assertEquals(0, mManager.getRecentlyClosedEntries(1).size());
        waitForViewToDisappear(title);
    }

    @Test
    @MediumTest
    @Feature({"RecentTabsPage"})
    public void testRecentlyClosedTabs_specialUrls() throws ExecutionException {
        mPage = loadRecentTabsPage();

        final RecentlyClosedTab aboutTab =
                new RecentlyClosedTab(0, 0, "About", new GURL("about:blank"), null);
        final RecentlyClosedTab chromeTab =
                new RecentlyClosedTab(1, 0, "Chrome", new GURL("chrome://version"), null);
        final RecentlyClosedTab chromeNativeTab =
                new RecentlyClosedTab(
                        2, 0, "Chrome-Native", new GURL("chrome-native://newtab"), null);

        setRecentlyClosedEntries(Arrays.asList(aboutTab, chromeTab, chromeNativeTab));
        assertEquals(3, mManager.getRecentlyClosedEntries(3).size());

        // For special URLs, the domain part should show the full URL spec.
        View aboutDomainView = waitForView("about:blank");
        assertThat(aboutDomainView, instanceOf(TextView.class));
        assertEquals(View.VISIBLE, aboutDomainView.getVisibility());

        View chromeDomainView = waitForView("chrome://version");
        assertThat(chromeDomainView, instanceOf(TextView.class));
        assertEquals(View.VISIBLE, chromeDomainView.getVisibility());

        View chromeNativeDomainView = waitForView("chrome-native://newtab");
        assertThat(chromeNativeDomainView, instanceOf(TextView.class));
        assertEquals(View.VISIBLE, chromeNativeDomainView.getVisibility());
    }

    @Test
    @MediumTest
    @Feature({"RecentTabsPage"})
    public void testRecentlyClosedGroupColor() throws ExecutionException {
        mPage = loadRecentTabsPage();
        // Set a recently closed group and confirm a view is rendered for it.
        final RecentlyClosedGroup group = new RecentlyClosedGroup(2, 0, "Group Title", COLOR_ID);

        setRecentlyClosedEntries(Collections.singletonList(group));
        assertEquals(1, mManager.getRecentlyClosedEntries(1).size());
        final String title = group.getTitle();
        waitForView(title);

        ImageView iconView = mPage.getView().findViewById(R.id.row_icon);
        assertNotNull(iconView.getBackground());
        assertEquals(View.VISIBLE, iconView.getVisibility());
        assertThat(iconView.getBackground(), instanceOf(GradientDrawable.class));

        GradientDrawable bgDrawable = (GradientDrawable) iconView.getBackground();
        assertEquals(GradientDrawable.OVAL, bgDrawable.getShape());
        assertEquals(
                ColorStateList.valueOf(
                        TabGroupColorPickerUtils.getTabGroupColorPickerItemColor(
                                mActivity, COLOR_ID, /* isIncognito= */ false)),
                bgDrawable.getColor());
    }

    @Test
    @MediumTest
    @Feature({"RecentTabsPage"})
    public void testRecentlyClosedGroupIconDoesNotPersist() throws ExecutionException {
        mPage = loadRecentTabsPage();
        // Set a recently closed group and confirm a view is rendered for it.
        final RecentlyClosedGroup group = new RecentlyClosedGroup(2, 0, "Group Title", COLOR_ID);

        setRecentlyClosedEntries(Collections.singletonList(group));
        assertEquals(1, mManager.getRecentlyClosedEntries(1).size());
        final String groupString =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> {
                            return mActivity
                                    .getResources()
                                    .getString(
                                            R.string.recent_tabs_group_closure_with_title,
                                            group.getTitle());
                        });
        final View view = waitForView(groupString);

        // Test clicking the group to simulate an open action.
        final int groupIdx = !DeviceFormFactor.isNonMultiDisplayContextOnTablet(mActivity) ? 0 : 1;
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mPage.performChildClickForTesting(groupIdx, 0);
                });
        verify(mManager, times(1)).openRecentlyClosedEntry(mTabModel, group);

        // Clear the recently closed tabs with the context menu and confirm the view is gone.
        openContextMenuAndInvokeItem(view, R.string.remove_all);
        assertEquals(0, mManager.getRecentlyClosedEntries(1).size());
        waitForViewToDisappear(groupString);

        // Check that the remaining show history row item does not have an icon visible.
        ImageView iconView = mPage.getView().findViewById(R.id.row_icon);
        assertEquals(View.GONE, iconView.getVisibility());
    }

    @Test
    @LargeTest
    @Feature({"RecentTabsPage", "RenderTest"})
    // Disable sign-in to suppress sign-in promo, as it's unrelated to this render test.
    @Policies.Add(@Policies.Item(key = "BrowserSignin", string = "0"))
    public void testRecentlyClosedGroup_WithTitle() throws Exception {
        mPage = loadRecentTabsPage();
        // Set a recently closed group and confirm a view is rendered for it.
        final RecentlyClosedGroup group = new RecentlyClosedGroup(2, 0, "Group Title", COLOR_ID);
        TabGroupId tabGroupId = TabGroupId.fromRawToken(new Token(27839L, 4789L));
        group.getTabs()
                .add(
                        new RecentlyClosedTab(
                                0,
                                0,
                                "Tab Title 0",
                                new GURL("https://www.example.com/url/0"),
                                tabGroupId));
        group.getTabs()
                .add(
                        new RecentlyClosedTab(
                                1,
                                0,
                                "Tab Title 1",
                                new GURL("https://www.example.com/url/1"),
                                tabGroupId));
        setRecentlyClosedEntries(Collections.singletonList(group));
        assertEquals(1, mManager.getRecentlyClosedEntries(1).size());
        final String groupString =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> {
                            return mActivity
                                    .getResources()
                                    .getString(
                                            R.string.recent_tabs_group_closure_with_title,
                                            group.getTitle());
                        });
        final int accessibilityResId =
                R.string.recent_tabs_group_closure_with_title_with_color_accessibility;
        final String groupAccessibilityString =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> {
                            Resources res = mActivity.getResources();
                            final @StringRes int colorDesc =
                                    TabGroupColorPickerUtils
                                            .getTabGroupColorPickerItemColorAccessibilityString(
                                                    group.getColor());
                            return res.getString(
                                    accessibilityResId, group.getTitle(), res.getString(colorDesc));
                        });
        final View view = waitForView(groupString);
        assertEquals(groupAccessibilityString, view.getContentDescription());

        mRenderTestRule.render(mPage.getView(), "recently_closed_group_with_title");

        final int groupIdx = !DeviceFormFactor.isNonMultiDisplayContextOnTablet(mActivity) ? 0 : 1;
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mPage.performChildClickForTesting(groupIdx, 0);
                });
        verify(mManager, times(1)).openRecentlyClosedEntry(mTabModel, group);

        // Clear the recently closed tabs with the context menu and confirm the view is gone.
        openContextMenuAndInvokeItem(view, R.string.remove_all);
        assertEquals(0, mManager.getRecentlyClosedEntries(1).size());
        waitForViewToDisappear(groupString);
    }

    @Test
    @LargeTest
    @Feature({"RecentTabsPage", "RenderTest"})
    // Disable sign-in to suppress sign-in promo, as it's unrelated to this render test.
    @Policies.Add(@Policies.Item(key = "BrowserSignin", string = "0"))
    public void testRecentlyClosedGroup_WithoutTitle() throws Exception {
        mPage = loadRecentTabsPage();
        long time = getValidTimestampForEntry();
        // Set a recently closed group and confirm a view is rendered for it.
        final RecentlyClosedGroup group = new RecentlyClosedGroup(2, time, null, COLOR_ID);
        TabGroupId tabGroupId = TabGroupId.fromRawToken(new Token(798L, 4389L));
        group.getTabs()
                .add(
                        new RecentlyClosedTab(
                                0,
                                time,
                                "Tab Title 0",
                                new GURL("https://www.example.com/url/0"),
                                tabGroupId));
        group.getTabs()
                .add(
                        new RecentlyClosedTab(
                                1,
                                time,
                                "Tab Title 1",
                                new GURL("https://www.example.com/url/1"),
                                tabGroupId));
        setRecentlyClosedEntries(Collections.singletonList(group));
        assertEquals(1, mManager.getRecentlyClosedEntries(1).size());
        final String groupString =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> {
                            return mActivity
                                    .getResources()
                                    .getQuantityString(
                                            R.plurals.recent_tabs_group_closure_without_title,
                                            group.getTabs().size(),
                                            group.getTabs().size());
                        });
        final int accessibilityResId =
                R.plurals.recent_tabs_group_closure_without_title_with_color_accessibility;
        final String groupAccessibilityString =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> {
                            Resources res = mActivity.getResources();
                            final @StringRes int colorDesc =
                                    TabGroupColorPickerUtils
                                            .getTabGroupColorPickerItemColorAccessibilityString(
                                                    group.getColor());
                            return res.getQuantityString(
                                    accessibilityResId,
                                    group.getTabs().size(),
                                    group.getTabs().size(),
                                    res.getString(colorDesc));
                        });
        List<String> domainList = new ArrayList<>();
        for (RecentlyClosedTab tab : group.getTabs()) {
            String domain = UrlUtilities.getDomainAndRegistry(tab.getUrl().getSpec(), false);
            domainList.add(domain);
        }
        final String groupDomainString =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> {
                            return mActivity
                                    .getResources()
                                    .getQuantityString(
                                            R.plurals.recent_tabs_group_closure_domain_text,
                                            group.getTabs().size(),
                                            group.getTabs().size(),
                                            String.join(", ", domainList));
                        });
        final View view = waitForTabCountTitleView(groupString);
        assertEquals(groupAccessibilityString, view.getContentDescription());
        final TextView domainView = (TextView) waitForView(groupDomainString);
        assertEquals(groupDomainString, domainView.getText());

        mRenderTestRule.render(mPage.getView(), "recently_closed_group_without_title");

        final int groupIdx = !DeviceFormFactor.isNonMultiDisplayContextOnTablet(mActivity) ? 0 : 1;
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mPage.performChildClickForTesting(groupIdx, 0);
                });
        verify(mManager, times(1)).openRecentlyClosedEntry(mTabModel, group);

        // Clear the recently closed tabs with the context menu and confirm the view is gone.
        openContextMenuAndInvokeItem(view, R.string.remove_all);
        assertEquals(0, mManager.getRecentlyClosedEntries(1).size());
        waitForViewToDisappear(groupString);
    }

    @Test
    @LargeTest
    @Feature({"RecentTabsPage", "RenderTest"})
    // Disable sign-in to suppress sign-in promo, as it's unrelated to this render test.
    @Policies.Add(@Policies.Item(key = "BrowserSignin", string = "0"))
    public void testRecentlyClosedBulkEvent() throws Exception {
        mPage = loadRecentTabsPage();
        long time = getValidTimestampForEntry();
        // Set a recently closed bulk event and confirm a view is rendered for it.
        final RecentlyClosedBulkEvent event = new RecentlyClosedBulkEvent(3, time);
        TabGroupId tabGroupId = TabGroupId.fromRawToken(new Token(1L, 2L));
        event.getTabGroupIdToTitleMap().put(tabGroupId, "Group 1 Title");
        event.getTabs()
                .add(
                        new RecentlyClosedTab(
                                0,
                                time,
                                "Tab Title 0",
                                new GURL("https://www.example.com/url/0"),
                                tabGroupId));
        event.getTabs()
                .add(
                        new RecentlyClosedTab(
                                1,
                                time,
                                "Tab Title 1",
                                new GURL("https://www.example.com/url/1"),
                                tabGroupId));
        event.getTabs()
                .add(
                        new RecentlyClosedTab(
                                2,
                                time,
                                "Tab Title 2",
                                new GURL("https://www.example.com/url/2"),
                                null));
        setRecentlyClosedEntries(Collections.singletonList(event));
        assertEquals(1, mManager.getRecentlyClosedEntries(1).size());
        final int size = event.getTabs().size();
        final String eventString =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> {
                            return mActivity
                                    .getResources()
                                    .getString(R.string.recent_tabs_bulk_closure, size);
                        });
        List<String> domainList = new ArrayList<>();
        for (RecentlyClosedTab tab : event.getTabs()) {
            String domain = UrlUtilities.getDomainAndRegistry(tab.getUrl().getSpec(), false);
            domainList.add(domain);
        }
        final String eventDomainString =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> {
                            return mActivity
                                    .getResources()
                                    .getQuantityString(
                                            R.plurals.recent_tabs_group_closure_domain_text,
                                            event.getTabs().size(),
                                            event.getTabs().size(),
                                            String.join(", ", domainList));
                        });
        final View view = waitForTabCountTitleView(eventString);
        final TextView domainView = (TextView) waitForView(eventDomainString);
        assertEquals(eventDomainString, domainView.getText());

        mRenderTestRule.render(mPage.getView(), "recently_closed_bulk_event");

        final int groupIdx = !DeviceFormFactor.isNonMultiDisplayContextOnTablet(mActivity) ? 0 : 1;
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mPage.performChildClickForTesting(groupIdx, 0);
                });
        verify(mManager, times(1)).openRecentlyClosedEntry(mTabModel, event);

        // Clear the recently closed tabs with the context menu and confirm the view is gone.
        openContextMenuAndInvokeItem(view, R.string.remove_all);
        assertEquals(0, mManager.getRecentlyClosedEntries(1).size());
        waitForViewToDisappear(eventString);
    }

    @Test
    @LargeTest
    @Feature({"RecentTabsPage", "RenderTest"})
    // Disable sign-in to suppress sign-in promo, as it's unrelated to this render test.
    @Policies.Add(@Policies.Item(key = "BrowserSignin", string = "0"))
    public void testRecentlyClosedWindows() throws Exception {
        mPage = loadRecentTabsPage();
        long time = getValidTimestampForEntry();
        String title1 = "Window 1";
        String activeTabTitle1 = "Google";
        String activeTabUrl1 = "https://www.google.com";
        String title2 = "Window 2";
        String activeTabTitle2 = "Experiments";
        String activeTabUrl2 = "chrome://flags";
        int tabCount = 3;
        // Set recently closed window events and confirm views are rendered for them.
        final RecentlyClosedWindow window1 =
                new RecentlyClosedWindow(
                        time,
                        /* instanceId= */ 0,
                        activeTabUrl1,
                        title1,
                        activeTabTitle1,
                        tabCount);
        final RecentlyClosedWindow window2 =
                new RecentlyClosedWindow(
                        time,
                        /* instanceId= */ 1,
                        activeTabUrl2,
                        title2,
                        activeTabTitle2,
                        tabCount);
        RecentlyClosedEntriesManager recentlyClosedEntriesManager =
                mActivity.getRecentlyClosedEntriesManagerForTesting();
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    recentlyClosedEntriesManager.onWindowsClosed(
                            Collections.singletonList(window2), /* isPermanentDeletion= */ false);
                    recentlyClosedEntriesManager.onWindowsClosed(
                            Collections.singletonList(window1), /* isPermanentDeletion= */ false);
                });
        assertEquals(2, recentlyClosedEntriesManager.getRecentlyClosedEntries().size());

        final String eventDescriptionString1 = "google.com and " + (tabCount - 1) + " other tabs";
        final String eventDescriptionString2 =
                activeTabUrl2 + " and " + (tabCount - 1) + " other tabs";
        View view1 = waitForView(title1);
        waitForView(eventDescriptionString1);
        View view2 = waitForView(title2);
        waitForView(eventDescriptionString2);
        assertEquals(
                mActivity
                        .getResources()
                        .getString(
                                R.string.recent_tabs_window_closure_with_title_accessibility,
                                title1),
                view1.getContentDescription());
        assertEquals(
                mActivity
                        .getResources()
                        .getString(
                                R.string.recent_tabs_window_closure_with_title_accessibility,
                                title2),
                view2.getContentDescription());

        mRenderTestRule.render(mPage.getView(), "recently_closed_windows");

        // Simulate restoration of a window.
        ThreadUtils.runOnUiThreadBlocking(
                () -> recentlyClosedEntriesManager.onWindowRestored(window1.getInstanceId()));

        // Verify that the entry for the restored window is removed.
        assertEquals(1, recentlyClosedEntriesManager.getRecentlyClosedEntries().size());
        waitForViewToDisappear(eventDescriptionString1);
    }

    @Test
    @LargeTest
    public void testRecentlyClosedWindow_WithoutTitle() throws Exception {
        mPage = loadRecentTabsPage();
        long time = getValidTimestampForEntry();
        String activeTabTitle = "Google";
        String activeTabUrl = "https://www.google.com";
        int tabCount = 3;

        final RecentlyClosedWindow window =
                new RecentlyClosedWindow(
                        time,
                        /* instanceId= */ 0,
                        activeTabUrl,
                        /* title= */ null,
                        activeTabTitle,
                        tabCount);
        RecentlyClosedEntriesManager recentlyClosedEntriesManager =
                mActivity.getRecentlyClosedEntriesManagerForTesting();
        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        recentlyClosedEntriesManager.onWindowsClosed(
                                Collections.singletonList(window),
                                /* isPermanentDeletion= */ false));
        assertEquals(1, recentlyClosedEntriesManager.getRecentlyClosedEntries().size());

        final String expectedWindowTitle =
                mActivity
                        .getResources()
                        .getQuantityString(
                                R.plurals.recent_tabs_group_closure_without_title,
                                tabCount,
                                tabCount);
        final String eventDescriptionString = "google.com and " + (tabCount - 1) + " other tabs";
        View view = waitForView(expectedWindowTitle);
        waitForView(eventDescriptionString);
        assertEquals(
                mActivity
                        .getResources()
                        .getQuantityString(
                                R.plurals.recent_tabs_window_closure_without_title_accessibility,
                                tabCount,
                                tabCount),
                view.getContentDescription());
    }

    @Test
    @LargeTest
    @Feature({"RecentTabsPage", "Multi-Profile"})
    @MinAndroidSdkLevel(
            value = VERSION_CODES.S,
            reason = "Multi-instance singleInstancePerTask requires API 31+")
    @Restriction(DeviceRestriction.RESTRICTION_TYPE_NON_AUTO)
    @EnableFeatures(ChromeFeatureList.ANDROID_MULTIPROFILE)
    @RequiresRestart("Soft-closes a secondary-profile window, leaving persisted instance state")
    @DisabledTest(
            message = "crbug.com/590138463: Closed other-profile window appears in Recent Tabs.")
    public void testRecentlyClosedWindows_doesNotIncludeOtherProfile() {
        RecentlyClosedEntriesManager recentlyClosedEntriesManager =
                mActivity.getRecentlyClosedEntriesManagerForTesting();
        // Clear the shared test tab manager so the secondary window creates its own bridge instead
        // of overwriting sManager's callback and leaving it pointing at a destroyed manager.
        RecentlyClosedEntriesManager.setRecentlyClosedTabManagerForTests(null);

        RegularNewTabPageStation secondWindow =
                mPageStation.openNewWindowInNewProfileFast("Secondary");
        // Navigate off the NTP so the closed window has a restorable regular tab.
        WebPageStation secondPage = secondWindow.loadAboutBlank();
        ChromeTabbedActivity secondActivity = secondPage.getActivity();
        int secondTaskId = secondActivity.getTaskId();
        // Wait for the task to leave AppTasks so getRecentlyClosedInstances() sees it as inactive.
        secondPage
                .runOnUiThreadTo(secondActivity::finishAndRemoveTask)
                .waitForAnd(
                        SimpleConditions.uiThreadCondition(
                                "Secondary window task removed",
                                () ->
                                        Condition.whether(
                                                AndroidTaskUtils.getAppTaskFromId(
                                                                mActivity, secondTaskId)
                                                        == null)))
                .reachLastStop();

        mPageStation.bringWindowToFront(/* possiblyAlreadyFulfilled= */ true);

        loadRecentTabsPage();
        assertEquals(
                "Secondary profile's closed window should not appear in Recent Tabs.",
                0,
                (int)
                        ThreadUtils.runOnUiThreadBlocking(
                                () ->
                                        recentlyClosedEntriesManager
                                                .getRecentlyClosedEntries()
                                                .size()));
    }

    @Test
    @LargeTest
    @Restriction(DeviceFormFactor.ONLY_TABLET)
    @DisableFeatures(ChromeFeatureList.IN_APP_WINDOW_MANAGER_DEPRECATION)
    public void testRecentlyClosedWindows_reachInstanceLimit_showInstanceCreationLimitMessage()
            throws Exception {
        // Simulate reaching the instance limit.
        MultiWindowUtils.setInstanceCountForTesting(3);
        MultiWindowUtils.setMaxInstancesForTesting(3);

        mPage = loadRecentTabsPage();
        long time = getValidTimestampForEntry();
        String title1 = "Window 1";
        String activeTabTitle1 = "Google";
        String activeTabUrl1 = "https://www.google.com";
        int tabCount = 3;

        // Create a recently closed window.
        final RecentlyClosedWindow window1 =
                new RecentlyClosedWindow(
                        time,
                        /* instanceId= */ 0,
                        activeTabUrl1,
                        title1,
                        activeTabTitle1,
                        tabCount);
        RecentlyClosedEntriesManager recentlyClosedEntriesManager =
                mActivity.getRecentlyClosedEntriesManagerForTesting();

        // Simulate open a recently closed window.
        ThreadUtils.runOnUiThreadBlocking(
                () -> recentlyClosedEntriesManager.openRecentlyClosedEntry(window1));

        // Verify the instance creation limit message is shown and entry is not removed.
        mActivityTestRule.waitForActivityCompletelyLoaded();
        CriteriaHelper.pollUiThread(
                () -> {
                    MessageDispatcher messageDispatcher =
                            MessageDispatcherProvider.from(mActivity.getWindowAndroid());
                    List<MessageStateHandler> messages =
                            MessagesTestHelper.getEnqueuedMessages(
                                    messageDispatcher,
                                    MessageIdentifier.MULTI_INSTANCE_CREATION_LIMIT);
                    return !messages.isEmpty();
                });
    }

    @Test
    @LargeTest
    @Restriction(DeviceFormFactor.TABLET_OR_DESKTOP)
    @EnableFeatures(ChromeFeatureList.IN_APP_WINDOW_MANAGER_DEPRECATION)
    public void
            testRecentlyClosedWindows_reachInstanceLimit_showInstanceCreationLimitMessage_windowManagerDeprecation()
                    throws Exception {
        // Mock ToastManager.
        ToastManager mockToastManager = mock(ToastManager.class);
        ToastManager.setInstanceForTesting(mockToastManager);

        // Simulate reaching the instance limit.
        MultiWindowUtils.setInstanceCountForTesting(3);
        MultiWindowUtils.setMaxInstancesForTesting(3);

        mPage = loadRecentTabsPage();
        long time = getValidTimestampForEntry();
        String title1 = "Window 1";
        String activeTabTitle1 = "Google";
        String activeTabUrl1 = "https://www.google.com";
        int tabCount = 3;

        // Create a recently closed window.
        final RecentlyClosedWindow window1 =
                new RecentlyClosedWindow(
                        time,
                        /* instanceId= */ 0,
                        activeTabUrl1,
                        title1,
                        activeTabTitle1,
                        tabCount);
        RecentlyClosedEntriesManager recentlyClosedEntriesManager =
                mActivity.getRecentlyClosedEntriesManagerForTesting();

        // Simulate open a recently closed window.
        ThreadUtils.runOnUiThreadBlocking(
                () -> recentlyClosedEntriesManager.openRecentlyClosedEntry(window1));

        // Verify that the toast is shown.
        verify(mockToastManager).requestShow(any(Toast.class));
    }

    @Test
    @LargeTest
    @Feature({"RecentTabsPage", "RenderTest"})
    // Disable sign-in to suppress sign-in promo, as it's unrelated to this render test.
    @Policies.Add(@Policies.Item(key = "BrowserSignin", string = "0"))
    public void testRemoveAllRecentlyClosedEntries() throws Exception {
        mPage = loadRecentTabsPage();
        String windowTitle = "Window 1";
        String activeTabTitle = "Google";
        String activeTabUrl = "https://www.google.com";
        int tabCount = 3;
        // Set a recently closed tab and a window event and confirm views are rendered.
        final RecentlyClosedWindow window =
                new RecentlyClosedWindow(
                        904881600000L, 0, activeTabUrl, windowTitle, activeTabTitle, tabCount);
        final RecentlyClosedTab tab =
                new RecentlyClosedTab(
                        0, 0, "Tab Title", new GURL("https://www.example.com/"), null);
        RecentlyClosedEntriesManager recentlyClosedEntriesManager =
                mActivity.getRecentlyClosedEntriesManagerForTesting();
        setRecentlyClosedEntries(List.of(tab));
        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        recentlyClosedEntriesManager.onWindowsClosed(
                                Collections.singletonList(window),
                                /* isPermanentDeletion= */ false));
        assertEquals(2, recentlyClosedEntriesManager.getRecentlyClosedEntries().size());

        final String windowDescriptionString = "google.com and " + (tabCount - 1) + " other tabs";
        View windowView = waitForView(windowTitle);
        waitForView(windowDescriptionString);
        waitForView(tab.getTitle());

        mRenderTestRule.render(mPage.getView(), "recently_closed_entries");

        // Confirm the recently closed entries are all gone after "Remove all" is clicked.
        openContextMenuAndInvokeItem(windowView, R.string.remove_all);
        assertEquals(0, recentlyClosedEntriesManager.getRecentlyClosedEntries().size());
        waitForViewToDisappear(windowDescriptionString);
    }

    @Test
    @LargeTest
    @Feature({"RecentTabsPage", "RenderTest"})
    @Policies.Add(@Policies.Item(key = "BrowserSignin", string = "0"))
    public void testListItem_PressedState() throws Exception {
        mPage = loadRecentTabsPage();
        final RecentlyClosedTab tab =
                new RecentlyClosedTab(
                        0, 0, "Tab Title", new GURL("https://www.example.com/"), null);
        setRecentlyClosedEntries(Collections.singletonList(tab));
        final View view = waitForView(tab.getTitle());

        // Perform a press action to activate the pressed state for the screenshot.
        onView(is(view)).perform(pressDown());

        mRenderTestRule.render(view, "recent_tabs_list_item_pressed");
    }

    @Test
    @LargeTest
    @Feature({"RecentTabsPage", "RenderTest"})
    @Policies.Add(@Policies.Item(key = "BrowserSignin", string = "0"))
    public void testListItem_HoverState() throws Exception {
        mPage = loadRecentTabsPage();
        final RecentlyClosedTab tab =
                new RecentlyClosedTab(
                        0, 0, "Tab Title", new GURL("https://www.example.com/"), null);
        setRecentlyClosedEntries(Collections.singletonList(tab));
        final View view = waitForView(tab.getTitle());

        // Perform a hover action to activate the hover state for the screenshot.
        onView(is(view)).perform(hover());

        mRenderTestRule.render(view, "recent_tabs_list_item_hovered");
    }

    @Test
    @LargeTest
    @Feature({"RecentTabsPage", "RenderTest"})
    @Policies.Add(@Policies.Item(key = "BrowserSignin", string = "0"))
    public void testCollapseIcon_HoverState() throws Exception {
        mPage = loadRecentTabsPage();
        final RecentlyClosedTab tab =
                new RecentlyClosedTab(
                        0, 0, "Tab Title", new GURL("https://www.example.com/"), null);
        setRecentlyClosedEntries(Collections.singletonList(tab));
        waitForView(tab.getTitle());
        final View groupView = mPage.getView().findViewById(R.id.recent_tabs_group_view);
        final View expandCollapseIcon = groupView.findViewById(R.id.expand_collapse_icon);

        // Perform a hover action to activate the hover state for the screenshot.
        onView(is(expandCollapseIcon)).perform(hover());

        mRenderTestRule.render(groupView, "recent_tabs_collapse_icon_hovered");
    }

    @Test
    @MediumTest
    @Feature({"RecentTabsPage"})
    public void testEmptyStateView() {
        mSigninTestRule.addAccount(TestAccounts.ACCOUNT1);
        SigninTestUtil.signinAndEnableHistorySync(
                mActivityTestRule.getProfile(/* incognito= */ false), TestAccounts.ACCOUNT1);

        // Open an empty recent tabs page and confirm empty view shows.
        mPage = loadRecentTabsPage();
        onView(
                        allOf(
                                withId(R.id.empty_state_container),
                                withParent(withId(R.id.legacy_sync_promo_view_frame_layout))))
                .check(matches(isDisplayed()));
    }

    @Test
    @MediumTest
    @Feature({"RecentTabsPage", "RenderTest"})
    public void testSigninPromoView() throws Exception {
        mSigninTestRule.addAccount(TestAccounts.ACCOUNT1);
        mPage = loadRecentTabsPage();

        mRenderTestRule.render(mPage.getView(), "signin_promo");
    }

    /**
     * Generates the specified number of {@link RecentlyClosedTab} instances and sets them on the
     * manager.
     */
    private void setRecentlyClosedEntries(List<RecentlyClosedEntry> entries) {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mManager.setRecentlyClosedEntries(entries);
                });
    }

    private RecentTabsPage loadRecentTabsPage() {
        RecentTabsPageStation recentTabsPage =
                mPageStation.loadPageProgrammatically(
                        RecentTabsPageStation.RECENT_TABS_URL, RecentTabsPageStation.newBuilder());
        mPageStation = recentTabsPage;
        return recentTabsPage.nativePageElement.get();
    }

    /**
     * Leaves and destroys the {@link RecentTabsPage} by navigating the tab to {@code about:blank}.
     */
    private void leaveRecentTabsPage() {
        mPageStation =
                mPageStation.loadPageProgrammatically(
                        ContentUrlConstants.ABOUT_BLANK_DISPLAY_URL, WebPageStation.newBuilder());
    }

    /** Waits for the view with the specified text to appear. */
    private View waitForView(final String text) {
        final ArrayList<View> views = new ArrayList<>();
        CriteriaHelper.pollUiThread(
                () -> {
                    mPage.getView().findViewsWithText(views, text, View.FIND_VIEWS_WITH_TEXT);
                    Criteria.checkThat(
                            "Could not find view with this text: " + text,
                            views.size(),
                            Matchers.is(1));
                });
        return views.get(0);
    }

    /** Waits for the view with the specified text to appear. */
    private View waitForTabCountTitleView(final String text) {
        final ArrayList<View> views = new ArrayList<>();
        CriteriaHelper.pollUiThread(
                () -> {
                    mPage.getView().findViewsWithText(views, text, View.FIND_VIEWS_WITH_TEXT);
                    Criteria.checkThat(
                            "Could not find views with this text: " + text,
                            views.size(),
                            Matchers.is(2));
                });
        return views.get(0);
    }

    /** Waits for the view with the specified text to disappear. */
    private void waitForViewToDisappear(final String text) {
        CriteriaHelper.pollUiThread(
                () -> {
                    ArrayList<View> views = new ArrayList<>();
                    mPage.getView().findViewsWithText(views, text, View.FIND_VIEWS_WITH_TEXT);
                    Criteria.checkThat(
                            "View with this text is still present: " + text,
                            views,
                            Matchers.empty());
                });
    }

    private static void openContextMenuAndInvokeItem(
            final View view, final @StringRes int stringId) {
        onView(is(view)).perform(longClick());
        onView(withText(stringId)).check(matches(isDisplayed())).perform(click());
    }

    /**
     * A custom ViewAction to simulate a hover event. This is necessary because Espresso does not
     * have a built-in hover action.
     */
    private static ViewAction hover() {
        return new ViewAction() {
            @Override
            public Matcher<View> getConstraints() {
                return isDisplayed();
            }

            @Override
            public String getDescription() {
                return "Simulate a hover event.";
            }

            @Override
            public void perform(UiController uiController, View view) {
                MotionEvent hoverEvent =
                        MotionEvent.obtain(
                                SystemClock.uptimeMillis(),
                                SystemClock.uptimeMillis(),
                                MotionEvent.ACTION_HOVER_ENTER,
                                view.getLeft() + view.getWidth() / 2,
                                view.getTop() + view.getHeight() / 2,
                                0);
                view.dispatchTouchEvent(hoverEvent);
            }
        };
    }

    /** A custom ViewAction to simulate a press event. */
    private static ViewAction pressDown() {
        return new ViewAction() {
            @Override
            public Matcher<View> getConstraints() {
                return isDisplayed();
            }

            @Override
            public String getDescription() {
                return "Simulate a press event.";
            }

            @Override
            public void perform(UiController uiController, View view) {
                MotionEvent downEvent =
                        MotionEvent.obtain(
                                SystemClock.uptimeMillis(),
                                SystemClock.uptimeMillis(),
                                MotionEvent.ACTION_DOWN,
                                view.getLeft() + view.getWidth() / 2,
                                view.getTop() + view.getHeight() / 2,
                                0);
                view.dispatchTouchEvent(downEvent);
            }
        };
    }

    private static long getValidTimestampForEntry() {
        return TimeUtils.currentTimeMillis() - TimeUnit.DAYS.toMillis(/* duration= */ 2);
    }
}
