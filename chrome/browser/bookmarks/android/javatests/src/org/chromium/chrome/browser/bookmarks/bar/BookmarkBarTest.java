// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.bookmarks.bar;

import static android.view.KeyEvent.KEYCODE_ENTER;
import static android.view.KeyEvent.META_ALT_ON;
import static android.view.KeyEvent.META_CTRL_ON;
import static android.view.KeyEvent.META_SHIFT_ON;

import static androidx.test.espresso.Espresso.onView;
import static androidx.test.espresso.Espresso.pressBack;
import static androidx.test.espresso.action.ViewActions.longClick;
import static androidx.test.espresso.action.ViewActions.pressKey;
import static androidx.test.espresso.assertion.ViewAssertions.doesNotExist;
import static androidx.test.espresso.assertion.ViewAssertions.matches;
import static androidx.test.espresso.matcher.RootMatchers.isPlatformPopup;
import static androidx.test.espresso.matcher.ViewMatchers.hasDescendant;
import static androidx.test.espresso.matcher.ViewMatchers.isDescendantOfA;
import static androidx.test.espresso.matcher.ViewMatchers.isDisplayed;
import static androidx.test.espresso.matcher.ViewMatchers.isFocusable;
import static androidx.test.espresso.matcher.ViewMatchers.withClassName;
import static androidx.test.espresso.matcher.ViewMatchers.withId;
import static androidx.test.espresso.matcher.ViewMatchers.withText;

import static org.hamcrest.Matchers.allOf;
import static org.hamcrest.Matchers.endsWith;
import static org.hamcrest.Matchers.is;
import static org.hamcrest.Matchers.not;
import static org.hamcrest.Matchers.notNullValue;
import static org.hamcrest.Matchers.nullValue;
import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertNotEquals;
import static org.junit.Assert.assertTrue;

import static org.chromium.base.test.transit.ViewFinder.waitForView;

import android.content.res.Configuration;
import android.os.SystemClock;
import android.view.InputDevice;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.View;
import android.view.ViewStub;

import androidx.annotation.IntDef;
import androidx.annotation.Nullable;
import androidx.test.espresso.UiController;
import androidx.test.espresso.ViewAction;
import androidx.test.espresso.action.EspressoKey;
import androidx.test.espresso.action.ViewActions;
import androidx.test.filters.MediumTest;

import org.hamcrest.Matcher;
import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;

import org.chromium.base.ThreadUtils;
import org.chromium.base.test.params.ParameterAnnotations.UseMethodParameter;
import org.chromium.base.test.params.ParameterAnnotations.UseRunnerDelegate;
import org.chromium.base.test.params.ParameterProvider;
import org.chromium.base.test.params.ParameterSet;
import org.chromium.base.test.params.ParameterizedRunner;
import org.chromium.base.test.util.Batch;
import org.chromium.base.test.util.Criteria;
import org.chromium.base.test.util.CriteriaHelper;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.test.util.Restriction;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.bookmarks.BookmarkModel;
import org.chromium.chrome.browser.bookmarks.bar.BookmarkBarUtils.BookmarkBarSettingChangeOrigin;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.test.ChromeActivityTestRule;
import org.chromium.chrome.test.ChromeJUnit4RunnerDelegate;
import org.chromium.chrome.test.OverrideContextWrapperTestRule;
import org.chromium.chrome.test.transit.AutoResetCtaTransitTestRule;
import org.chromium.chrome.test.transit.ChromeTransitTestRules;
import org.chromium.chrome.test.transit.page.WebPageStation;
import org.chromium.chrome.test.util.BookmarkTestUtil;
import org.chromium.components.bookmarks.BookmarkBarVisibilityState;
import org.chromium.components.bookmarks.BookmarkId;
import org.chromium.content_public.browser.test.util.TouchCommon;
import org.chromium.ui.base.DeviceFormFactor;
import org.chromium.ui.test.util.DeviceRestriction;
import org.chromium.url.GURL;

import java.lang.annotation.Retention;
import java.lang.annotation.RetentionPolicy;
import java.util.List;
import java.util.concurrent.Callable;
import java.util.concurrent.ExecutionException;
import java.util.stream.Collectors;
import java.util.stream.IntStream;

/** Integration tests for the bookmark bar feature. */
@Batch(Batch.PER_CLASS)
@Restriction({DeviceFormFactor.TABLET_OR_DESKTOP, DeviceRestriction.RESTRICTION_TYPE_NON_AUTO})
@RunWith(ParameterizedRunner.class)
@UseRunnerDelegate(ChromeJUnit4RunnerDelegate.class)
public class BookmarkBarTest {

    /** Where a click on a bookmark bar URL item opens the bookmark. */
    @IntDef({
        ClickResult.CURRENT_TAB,
        ClickResult.NEW_BACKGROUND_TAB,
        ClickResult.NEW_FOREGROUND_TAB,
        ClickResult.NEW_WINDOW
    })
    @Retention(RetentionPolicy.SOURCE)
    private @interface ClickResult {
        int CURRENT_TAB = 0;
        int NEW_BACKGROUND_TAB = 1;
        int NEW_FOREGROUND_TAB = 2;
        int NEW_WINDOW = 3;
    }

    /**
     * Every click on a bookmark bar URL item and what it does today, as (metaState, isMiddleClick,
     * ClickResult).
     */
    public static class ClickParams implements ParameterProvider {
        @Override
        public List<ParameterSet> getParameters() {
            return List.of(
                    new ParameterSet().value(0, false, ClickResult.CURRENT_TAB).name("NoModifier"),
                    new ParameterSet()
                            .value(META_CTRL_ON, false, ClickResult.NEW_BACKGROUND_TAB)
                            .name("Ctrl"),
                    new ParameterSet()
                            .value(0, true, ClickResult.NEW_BACKGROUND_TAB)
                            .name("Middle"),
                    new ParameterSet()
                            .value(META_SHIFT_ON, false, ClickResult.NEW_WINDOW)
                            .name("Shift"),
                    // Desktop opens a foreground tab.
                    new ParameterSet()
                            .value(
                                    META_CTRL_ON | META_SHIFT_ON,
                                    false,
                                    ClickResult.NEW_BACKGROUND_TAB)
                            .name("CtrlShift"),
                    // Desktop opens a foreground tab.
                    new ParameterSet()
                            .value(META_SHIFT_ON, true, ClickResult.NEW_BACKGROUND_TAB)
                            .name("MiddleShift"),
                    // Desktop opens nothing.
                    new ParameterSet()
                            .value(META_ALT_ON, false, ClickResult.CURRENT_TAB)
                            .name("Alt"),
                    // Desktop opens a split view.
                    new ParameterSet()
                            .value(
                                    META_CTRL_ON | META_ALT_ON,
                                    false,
                                    ClickResult.NEW_BACKGROUND_TAB)
                            .name("CtrlAlt"));
        }
    }

    @Rule
    public AutoResetCtaTransitTestRule mCtaTestRule =
            ChromeTransitTestRules.autoResetCtaActivityRule();

    @Rule
    public OverrideContextWrapperTestRule mOverrideContextRule =
            new OverrideContextWrapperTestRule();

    private WebPageStation mPage;
    private BookmarkModel mModel;
    private BookmarkId mDesktopFolderId;
    private @Nullable List<BookmarkId> mItemIds;

    @Before
    public void setUp() {
        mOverrideContextRule.setIsDesktop(true);
        BookmarkBarUtils.setActivityStateBookmarkBarCompatibleForTesting(true);

        mPage = mCtaTestRule.startOnBlankPage();
        ThreadUtils.runOnUiThreadBlocking(() -> setBookmarkBarSetting(/* enabled= */ true));
        waitForBookmarkBarVisibility(/* visible= */ true);
        BookmarkTestUtil.waitForBookmarkModelLoaded();
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mModel = mCtaTestRule.getActivity().getBookmarkModelForTesting();
                    mModel.removeAllUserBookmarks();
                    mDesktopFolderId = mModel.getDesktopFolderId();
                });
    }

    @After
    public void tearDown() {
        if (mItemIds != null && !mItemIds.isEmpty()) {
            ThreadUtils.runOnUiThreadBlocking(() -> mItemIds.forEach(mModel::deleteBookmark));
            mItemIds = null;
        }
        ThreadUtils.runOnUiThreadBlocking(() -> setBookmarkBarSetting(/* enabled= */ false));
    }

    @Test
    @MediumTest
    public void testOnAllBookmarksButtonClick() {
        waitForView(bookmarkBarItemWithText("All bookmarks")).click();
        waitForView(withClassName(endsWith("BookmarkToolbar")));
    }

    @Test
    @MediumTest
    public void testOnBookmarkBarToggledViaKeyboard() {
        final var activity = mCtaTestRule.getActivity();
        final var evt =
                new KeyEvent(
                        /* downTime= */ SystemClock.uptimeMillis(),
                        /* eventTime= */ SystemClock.uptimeMillis(),
                        KeyEvent.ACTION_DOWN,
                        KeyEvent.KEYCODE_B,
                        /* repeat= */ 0,
                        KeyEvent.META_CTRL_ON | KeyEvent.META_SHIFT_ON);

        // Set up.
        ThreadUtils.runOnUiThreadBlocking(() -> setBookmarkBarSetting(/* enabled= */ false));
        waitForBookmarkBarVisibility(/* visible= */ false);

        // Case: Toggle w/ feature allowed.
        ThreadUtils.runOnUiThreadBlocking(() -> activity.onKeyDown(evt.getKeyCode(), evt));
        waitForBookmarkBarVisibility(/* visible= */ true);
        ThreadUtils.runOnUiThreadBlocking(() -> activity.onKeyDown(evt.getKeyCode(), evt));
        waitForBookmarkBarVisibility(/* visible= */ false);

        // Case: Toggle w/ feature disallowed.
        BookmarkBarUtils.setActivityStateBookmarkBarCompatibleForTesting(false);
        ThreadUtils.runOnUiThreadBlocking(() -> activity.onKeyDown(evt.getKeyCode(), evt));
        waitForBookmarkBarVisibility(/* visible= */ false);
    }

    @Test
    @MediumTest
    @EnableFeatures(ChromeFeatureList.BOOKMARKS_BAR_NTP)
    public void testOnBookmarkBarToggledViaKeyboard_TriState() {
        final var activity = mCtaTestRule.getActivity();
        final var evt =
                new KeyEvent(
                        /* downTime= */ SystemClock.uptimeMillis(),
                        /* eventTime= */ SystemClock.uptimeMillis(),
                        KeyEvent.ACTION_DOWN,
                        KeyEvent.KEYCODE_B,
                        /* repeat= */ 0,
                        KeyEvent.META_CTRL_ON | KeyEvent.META_SHIFT_ON);

        // Case 1: Initial state ALWAYS_HIDE -> toggles to ALWAYS_SHOW.
        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        BookmarkBarUtils.setBookmarkBarVisibilityState(
                                activity.getProfileProviderSupplier().get().getOriginalProfile(),
                                BookmarkBarVisibilityState.ALWAYS_HIDE,
                                BookmarkBarSettingChangeOrigin.APPEARANCE_SETTINGS));
        waitForBookmarkBarVisibility(/* visible= */ false);

        ThreadUtils.runOnUiThreadBlocking(() -> activity.onKeyDown(evt.getKeyCode(), evt));
        waitForBookmarkBarVisibility(/* visible= */ true);

        // Case 2: Toggle when ALWAYS_SHOW -> toggles to ALWAYS_HIDE.
        ThreadUtils.runOnUiThreadBlocking(() -> activity.onKeyDown(evt.getKeyCode(), evt));
        waitForBookmarkBarVisibility(/* visible= */ false);

        // Case 3: Initial state ONLY_SHOW_ON_NTP (on blank page, not NTP) -> toggles to
        // ALWAYS_SHOW.
        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        BookmarkBarUtils.setBookmarkBarVisibilityState(
                                activity.getProfileProviderSupplier().get().getOriginalProfile(),
                                BookmarkBarVisibilityState.ONLY_SHOW_ON_NTP,
                                BookmarkBarSettingChangeOrigin.APPEARANCE_SETTINGS));
        waitForBookmarkBarVisibility(/* visible= */ false);

        ThreadUtils.runOnUiThreadBlocking(() -> activity.onKeyDown(evt.getKeyCode(), evt));
        waitForBookmarkBarVisibility(/* visible= */ true);
    }

    @Test
    @MediumTest
    @EnableFeatures(ChromeFeatureList.FLYOUT_IN_BOOKMARKS_BAR)
    public void testOnBookmarkFolderClick() throws ExecutionException {
        final String title = "Folder";
        mItemIds = List.of(addFolder(title));
        waitForView(bookmarkBarItemWithText(title)).click();

        // Check that the Bookmark Manager toolbar does not appear anymore when the folder is
        // clicked.
        onView(withClassName(endsWith("BookmarkToolbar"))).check(doesNotExist());

        // When the folder is empty, the list should be displayed.
        onView(withId(R.id.menu_list)).inRoot(isPlatformPopup()).check(matches(isDisplayed()));

        // The empty message should be displayed.
        onView(allOf(withText(R.string.bookmarks_bar_empty_message), isDisplayed()))
                .inRoot(isPlatformPopup())
                .check(matches(isDisplayed()));
    }

    @Test
    @MediumTest
    @DisableFeatures(ChromeFeatureList.ANDROID_BOOKMARK_BAR_UI_CONTROLLER)
    @UseMethodParameter(ClickParams.class)
    public void testOnBookmarkItemClick(
            int metaState, boolean isMiddleClick, @ClickResult int expectedResult)
            throws ExecutionException {
        clickBookmarkAndExpect(metaState, isMiddleClick, expectedResult);
    }

    @Test
    @MediumTest
    @EnableFeatures(ChromeFeatureList.ANDROID_BOOKMARK_BAR_UI_CONTROLLER)
    @UseMethodParameter(ClickParams.class)
    public void testOnBookmarkItemClick_UiController(
            int metaState, boolean isMiddleClick, @ClickResult int javaResult)
            throws ExecutionException {
        @ClickResult int expectedResult = javaResult;
        if ((isMiddleClick || (metaState & META_CTRL_ON) != 0)
                && (metaState & META_SHIFT_ON) != 0) {
            expectedResult = ClickResult.NEW_FOREGROUND_TAB;
        }
        clickBookmarkAndExpect(metaState, isMiddleClick, expectedResult);
    }

    private void clickBookmarkAndExpect(
            int metaState, boolean isMiddleClick, @ClickResult int expectedResult)
            throws ExecutionException {
        final Tab originalTab = getCurrentTab();
        final GURL originalUrl = originalTab.getUrl();
        final int initialTabCount = mCtaTestRule.tabsCount(/* incognito= */ false);
        final String title = "Google";
        final GURL url = getTestServerUrl("/chrome/test/data/android/google.html");
        mItemIds = List.of(addBookmark(/* index= */ 0, title, url));
        final ViewAction click = isMiddleClick ? middleClickWith(metaState) : clickWith(metaState);
        final Runnable clickItem =
                () -> waitForView(bookmarkBarItemWithText(title)).performViewAction(click);

        if (expectedResult == ClickResult.NEW_WINDOW) {
            final WebPageStation newWindow =
                    mPage.runTo(clickItem)
                            .reach(
                                    WebPageStation.newBuilder()
                                            .withExpectedUrlSubstring(url.getSpec())
                                            .inNewWindow());
            assertNotEquals(mCtaTestRule.getActivity(), newWindow.getActivity());
            ThreadUtils.runOnUiThreadBlocking(
                    () -> {
                        assertEquals(
                                initialTabCount, mCtaTestRule.tabsCount(/* incognito= */ false));
                        assertEquals(originalTab, getCurrentTab());
                        assertEquals(originalUrl, originalTab.getUrl());
                    });
            // The window's deferred startup registers a resetter on the UI thread, which
            // deadlocks with the resetters run before the next test. Let it finish first.
            assertTrue(ChromeActivityTestRule.waitForDeferredStartup(newWindow.getActivity()));
            return;
        }

        clickItem.run();
        CriteriaHelper.pollUiThread(
                () -> {
                    if (expectedResult == ClickResult.NEW_FOREGROUND_TAB) {
                        final Tab currentTab = getCurrentTab();
                        Criteria.checkThat(
                                mCtaTestRule.tabsCount(/* incognito= */ false),
                                is(initialTabCount + 1));
                        Criteria.checkThat(currentTab, notNullValue());
                        Criteria.checkThat(currentTab, is(not(originalTab)));
                        Criteria.checkThat(currentTab.getUrl(), is(url));
                        return;
                    }
                    Criteria.checkThat(getCurrentTab(), is(originalTab));
                    if (expectedResult == ClickResult.CURRENT_TAB) {
                        Criteria.checkThat(
                                mCtaTestRule.tabsCount(/* incognito= */ false),
                                is(initialTabCount));
                        Criteria.checkThat(originalTab.getUrl(), is(url));
                        return;
                    }
                    Criteria.checkThat(
                            mCtaTestRule.tabsCount(/* incognito= */ false),
                            is(initialTabCount + 1));
                    Criteria.checkThat(originalTab.getUrl(), is(originalUrl));
                    Criteria.checkThat(getLastTab().getUrl(), is(url));
                });
    }

    @Test
    @MediumTest
    @DisableFeatures(ChromeFeatureList.ANDROID_BOOKMARK_BAR_UI_CONTROLLER)
    public void testOnBookmarkItemClick_JavascriptBookmarklet() throws ExecutionException {
        verifyJavascriptBookmarkletClick();
    }

    @Test
    @MediumTest
    @EnableFeatures(ChromeFeatureList.ANDROID_BOOKMARK_BAR_UI_CONTROLLER)
    public void testOnBookmarkItemClick_JavascriptBookmarklet_UiController()
            throws ExecutionException {
        verifyJavascriptBookmarkletClick();
    }

    private void verifyJavascriptBookmarkletClick() throws ExecutionException {
        final GURL pageUrl = getTestServerUrl("/chrome/test/data/android/google.html");
        mCtaTestRule.loadUrl(pageUrl);
        final Tab originalTab = getCurrentTab();
        final int initialTabCount = mCtaTestRule.tabsCount(/* incognito= */ false);

        final String title = "Bookmarklet";
        final GURL jsUrl = new GURL("javascript:void(document.title='BookmarkletRan')");
        mItemIds = List.of(addBookmark(/* index= */ 0, title, jsUrl));

        // Ctrl+click is a no-op since bookmarklets cannot open in new tabs.
        waitForView(bookmarkBarItemWithText(title)).performViewAction(clickWith(META_CTRL_ON));
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    assertEquals(initialTabCount, mCtaTestRule.tabsCount(/* incognito= */ false));
                    assertEquals(originalTab, getCurrentTab());
                    assertNotEquals("BookmarkletRan", originalTab.getTitle());
                });

        waitForView(bookmarkBarItemWithText(title)).click();
        CriteriaHelper.pollUiThread(
                () -> {
                    final Tab currentTab = getCurrentTab();
                    Criteria.checkThat(
                            mCtaTestRule.tabsCount(/* incognito= */ false), is(initialTabCount));
                    Criteria.checkThat(currentTab, is(originalTab));
                    Criteria.checkThat(currentTab.getUrl(), is(pageUrl));
                    Criteria.checkThat(currentTab.getTitle(), is("BookmarkletRan"));
                });
    }

    @Test
    @MediumTest
    public void testOnBookmarkItemControlClick() throws ExecutionException {
        // Set up.
        final String title = "Google";
        final GURL url = getTestServerUrl("/chrome/test/data/android/google.html");
        mItemIds = List.of(addBookmark(/* index= */ 0, title, url));

        {
            // Case: perform control-click via touch.
            final Tab originalTab = getCurrentTab();
            final GURL originalUrl = originalTab.getUrl();
            waitForView(bookmarkBarItemWithText(title)).performViewAction(clickWith(META_CTRL_ON));
            CriteriaHelper.pollUiThread(
                    () -> {
                        final Tab currentTab = getCurrentTab();
                        Criteria.checkThat(currentTab, is(originalTab));
                        Criteria.checkThat(currentTab, notNullValue());
                        Criteria.checkThat(currentTab.getUrl(), notNullValue());
                        Criteria.checkThat(currentTab.getUrl(), is(originalUrl));

                        final Tab lastTab = getLastTab();
                        Criteria.checkThat(lastTab, is(not(currentTab)));
                        Criteria.checkThat(lastTab, notNullValue());
                        Criteria.checkThat(lastTab.getUrl(), notNullValue());
                        Criteria.checkThat(lastTab.getUrl(), is(url));
                    });
        }

        {
            // Case: perform ENTER-click to ensure control-click via touch is not sticky.
            final Tab originalTab = getCurrentTab();
            var item = waitForView(bookmarkBarItemWithText(title));
            item.performViewAction(focus());
            item.performViewAction(pressKey(KEYCODE_ENTER));
            CriteriaHelper.pollUiThread(
                    () -> {
                        final Tab currentTab = getCurrentTab();
                        Criteria.checkThat(currentTab, is(originalTab));
                        Criteria.checkThat(currentTab, notNullValue());
                        Criteria.checkThat(currentTab.getUrl(), notNullValue());
                        Criteria.checkThat(currentTab.getUrl(), is(url));
                    });
        }
    }

    @Test
    @MediumTest
    public void testOnConfigurationChange() {
        waitForBookmarkBarVisibility(/* visible= */ true);

        // Case: Configuration changed to disallow feature.
        BookmarkBarUtils.setActivityStateBookmarkBarCompatibleForTesting(false);
        ThreadUtils.runOnUiThreadBlocking(this::notifyConfigurationChanged);
        waitForBookmarkBarVisibility(/* visible= */ false);

        // Case: Configuration changed to allow feature.
        BookmarkBarUtils.setActivityStateBookmarkBarCompatibleForTesting(true);
        ThreadUtils.runOnUiThreadBlocking(this::notifyConfigurationChanged);
        waitForBookmarkBarVisibility(/* visible= */ true);
    }

    @Test
    @MediumTest
    public void testOnOverflowButtonClick() {
        final GURL url = getTestServerUrl("/chrome/test/data/android/google.html");
        mItemIds =
                IntStream.range(0, 100)
                        .mapToObj(i -> itemOrNull(() -> addBookmark(i, "" + i, url)))
                        .collect(Collectors.toList());
        waitForView(bookmarkBarOverflowButton()).click();
        // The full-screen Bookmark Manager should not appear.
        onView(bookmarkManagerToolbarWithText("Bookmarks bar")).check(doesNotExist());
        // Check that a popup menu list is displayed.
        onView(withId(R.id.menu_list)).inRoot(isPlatformPopup()).check(matches(isDisplayed()));
        pressBack(); // Dismiss for batched test.
    }

    @Test
    @MediumTest
    @EnableFeatures(ChromeFeatureList.BOOKMARKS_BAR_CONTEXT_MENU)
    public void testOnBookmarkItemLongClick() throws ExecutionException {
        final String title = "Google";
        final GURL url = getTestServerUrl("/chrome/test/data/android/google.html");
        mItemIds = List.of(addBookmark(/* index= */ 0, title, url));

        waitForView(bookmarkBarItemWithText(title)).performViewAction(longClick());

        // Check that a popup menu list is displayed.
        onView(withId(R.id.menu_list)).inRoot(isPlatformPopup()).check(matches(isDisplayed()));
        pressBack(); // Dismiss for batched test.
    }

    @Test
    @MediumTest
    @EnableFeatures(ChromeFeatureList.BOOKMARKS_BAR_CONTEXT_MENU)
    public void testOnBookmarkBarEmptySpaceLongClick() {
        waitForView(withId(R.id.bookmark_bar)).performViewAction(longClick());

        // Check that a popup menu list is displayed.
        onView(withId(R.id.menu_list)).inRoot(isPlatformPopup()).check(matches(isDisplayed()));
        pressBack(); // Dismiss for batched test.
    }

    @Test
    @MediumTest
    @EnableFeatures(ChromeFeatureList.BOOKMARKS_BAR_CONTEXT_MENU)
    public void testOnBookmarkBarItemsContainerEmptySpaceLongClick() throws ExecutionException {
        // Add a single bookmark so the items container has a non-zero height.
        final String title = "Test Bookmark";
        final GURL url = getTestServerUrl("/chrome/test/data/android/google.html");
        mItemIds = List.of(addBookmark(/* index= */ 0, title, url));

        waitForView(withId(R.id.bookmark_bar_items_container)).performViewAction(longClick());

        // Check that a popup menu list is displayed.
        onView(withId(R.id.menu_list)).inRoot(isPlatformPopup()).check(matches(isDisplayed()));
        pressBack(); // Dismiss for batched test.
    }

    private @Nullable BookmarkId addBookmark(int index, String title, GURL url)
            throws ExecutionException {
        return BookmarkTestUtil.addBookmark(
                mCtaTestRule.getActivityTestRule(),
                mModel,
                index,
                title,
                url,
                /* parent= */ mDesktopFolderId);
    }

    private @Nullable BookmarkId addFolder(String title) throws ExecutionException {
        return BookmarkTestUtil.addFolder(
                mCtaTestRule.getActivityTestRule(), mModel, title, /* parent= */ mDesktopFolderId);
    }

    private Matcher<View> bookmarkBarItemWithText(String text) {
        return allOf(
                isDescendantOfA(withClassName(endsWith("BookmarkBar"))),
                withClassName(endsWith("BookmarkBarButton")),
                hasDescendant(withText(text)));
    }

    private Matcher<View> bookmarkBarOverflowButton() {
        return allOf(
                isDescendantOfA(withClassName(endsWith("BookmarkBar"))),
                withId(R.id.bookmark_bar_overflow_button));
    }

    private Matcher<View> bookmarkManagerToolbarWithText(String text) {
        return allOf(isDescendantOfA(withClassName(endsWith("BookmarkToolbar"))), withText(text));
    }

    private ViewAction clickWith(int metaState) {
        return new ViewAction() {
            @Override
            public Matcher<View> getConstraints() {
                return isDisplayed();
            }

            @Override
            public String getDescription() {
                return String.format("clickWith(metaState=%d)", metaState);
            }

            @Override
            public void perform(UiController uiController, View view) {
                TouchCommon.singleClickView(view, metaState);
            }
        };
    }

    private ViewAction middleClickWith(int metaState) {
        return new ViewAction() {
            @Override
            public Matcher<View> getConstraints() {
                return isDisplayed();
            }

            @Override
            public String getDescription() {
                return String.format("middleClickWith(metaState=%d)", metaState);
            }

            @Override
            public void perform(UiController uiController, View view) {
                // A test can't set ACTION_BUTTON_RELEASE's action button, so do what its handler
                // does: press the middle button, then click. Releasing resets the button state.
                final long now = SystemClock.uptimeMillis();
                final MotionEvent.PointerProperties properties =
                        new MotionEvent.PointerProperties();
                properties.id = 0;
                properties.toolType = MotionEvent.TOOL_TYPE_MOUSE;
                final MotionEvent.PointerCoords coords = new MotionEvent.PointerCoords();
                coords.x = view.getWidth() / 2f;
                coords.y = view.getHeight() / 2f;
                final MotionEvent event =
                        MotionEvent.obtain(
                                now,
                                now,
                                MotionEvent.ACTION_DOWN,
                                /* pointerCount= */ 1,
                                new MotionEvent.PointerProperties[] {properties},
                                new MotionEvent.PointerCoords[] {coords},
                                metaState,
                                MotionEvent.BUTTON_TERTIARY,
                                /* xPrecision= */ 1f,
                                /* yPrecision= */ 1f,
                                /* deviceId= */ 0,
                                /* edgeFlags= */ 0,
                                InputDevice.SOURCE_MOUSE,
                                /* flags= */ 0);
                view.onTouchEvent(event);
                view.performClick();
                event.setAction(MotionEvent.ACTION_UP);
                view.onTouchEvent(event);
                event.recycle();
            }
        };
    }

    private ViewAction focus() {
        return new ViewAction() {
            @Override
            public Matcher<View> getConstraints() {
                return allOf(isDisplayed(), isFocusable());
            }

            @Override
            public String getDescription() {
                return "focus";
            }

            @Override
            public void perform(UiController uiController, View view) {
                // NOTE: Focus doesn't exist in touch mode except under special circumstances.
                // Temporarily enable focusability to ensure the focus request can succeed.
                // See https://android-developers.googleblog.com/2008/12/touch-mode.html.
                final boolean isFocusableInTouchMode = view.isFocusableInTouchMode();
                view.setFocusableInTouchMode(true);
                view.requestFocus();
                CriteriaHelper.pollUiThreadNested(view::isFocused);
                view.setFocusableInTouchMode(isFocusableInTouchMode);
            }
        };
    }

    private @Nullable Tab getCurrentTab() {
        return mCtaTestRule.getActivityTab();
    }

    private @Nullable Tab getLastTab() {
        final var tabModel = mCtaTestRule.getActivity().getCurrentTabModel();
        return ThreadUtils.runOnUiThreadBlocking(() -> tabModel.getTabAt(tabModel.getCount() - 1));
    }

    private GURL getTestServerUrl(String relativeUrl) {
        return new GURL(mCtaTestRule.getTestServer().getURL(relativeUrl));
    }

    private void notifyConfigurationChanged() {
        final var activity = mCtaTestRule.getActivity();
        final var newConfig = new Configuration(activity.getSavedConfigurationForTesting());
        activity.onConfigurationChanged(newConfig);
    }

    private @Nullable <T> T itemOrNull(Callable<T> callable) {
        try {
            return callable.call();
        } catch (Throwable e) {
            return null;
        }
    }

    private ViewAction pressKey(int keyCode) {
        return pressKey(keyCode, /* metaState= */ 0);
    }

    private ViewAction pressKey(int keyCode, int metaState) {
        final var isAltPressed = (metaState & META_ALT_ON) != 0;
        final var isCtrlPressed = (metaState & META_CTRL_ON) != 0;
        final var isShiftPressed = (metaState & META_SHIFT_ON) != 0;
        return ViewActions.pressKey(
                new EspressoKey.Builder()
                        .withAltPressed(isAltPressed)
                        .withCtrlPressed(isCtrlPressed)
                        .withKeyCode(keyCode)
                        .withShiftPressed(isShiftPressed)
                        .build());
    }

    private void setBookmarkBarSetting(boolean enabled) {
        final var activity = mCtaTestRule.getActivity();
        final var profile = activity.getProfileProviderSupplier().get().getOriginalProfile();
        if (ChromeFeatureList.isEnabled(ChromeFeatureList.BOOKMARKS_BAR_NTP)) {
            BookmarkBarUtils.setBookmarkBarVisibilityState(
                    profile,
                    enabled
                            ? BookmarkBarVisibilityState.ALWAYS_SHOW
                            : BookmarkBarVisibilityState.ALWAYS_HIDE,
                    BookmarkBarSettingChangeOrigin.APPEARANCE_SETTINGS);
        } else {
            BookmarkBarUtils.setUserPrefsShowBookmarksBar(
                    profile, enabled, /* fromKeyboardShortcut= */ false);
        }
    }

    private void waitForBookmarkBarVisibility(boolean visible) {
        CriteriaHelper.pollUiThread(
                () -> {
                    final var activity = mCtaTestRule.getActivity();
                    final var view = activity.<BookmarkBar>findViewById(R.id.bookmark_bar);
                    final var viewStub = activity.<ViewStub>findViewById(R.id.bookmark_bar_stub);
                    if (visible) {
                        Criteria.checkThat(view, is(notNullValue()));
                        Criteria.checkThat(view.getVisibility(), is(View.VISIBLE));
                        Criteria.checkThat(view.isLaidOut(), is(true));
                        Criteria.checkThat(viewStub, is(nullValue()));
                    } else {
                        // When the BookmarkBar is not visible, it can be that it has not been
                        // constructed a first time, or it was constructed and is now hidden.
                        if (viewStub == null) {
                            // A null viewStub should mean the view is non-null but GONE.
                            Criteria.checkThat(view, is(notNullValue()));
                            Criteria.checkThat(view.getVisibility(), is(View.GONE));
                        } else {
                            Criteria.checkThat(view, is(nullValue()));
                        }
                    }
                });
    }
}
