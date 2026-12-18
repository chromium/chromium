// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.bookmarks;

import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotEquals;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertTrue;

import static org.chromium.build.NullUtil.assertNonNull;
import static org.chromium.chrome.browser.url_constants.UrlConstantResolver.getOriginalNativeBookmarksUrl;

import android.app.Instrumentation;
import android.app.Instrumentation.ActivityMonitor;
import android.os.Build.VERSION_CODES;
import android.view.View;
import android.view.ViewGroup;
import android.view.ViewStub;
import android.widget.TextView;

import androidx.recyclerview.widget.RecyclerView;
import androidx.test.filters.LargeTest;
import androidx.test.platform.app.InstrumentationRegistry;

import org.hamcrest.Matchers;
import org.junit.After;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;

import org.chromium.base.ThreadUtils;
import org.chromium.base.test.util.ApplicationTestUtils;
import org.chromium.base.test.util.Batch;
import org.chromium.base.test.util.CallbackHelper;
import org.chromium.base.test.util.Criteria;
import org.chromium.base.test.util.CriteriaHelper;
import org.chromium.base.test.util.Feature;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.test.util.MinAndroidSdkLevel;
import org.chromium.base.test.util.Restriction;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.ChromeTabbedActivity;
import org.chromium.chrome.browser.app.bookmarks.BookmarkActivity;
import org.chromium.chrome.browser.bookmarks.bar.BookmarkBarUtils;
import org.chromium.chrome.browser.bookmarks.bar.BookmarkBarUtils.BookmarkBarSettingChangeOrigin;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.ui.signin.signin_promo.SigninPromoCoordinator;
import org.chromium.chrome.test.ChromeJUnit4ClassRunner;
import org.chromium.chrome.test.transit.ChromeTransitTestRules;
import org.chromium.chrome.test.transit.FreshCtaTransitTestRule;
import org.chromium.chrome.test.transit.MultiProfileCleanupRule;
import org.chromium.chrome.test.transit.ntp.RegularNewTabPageStation;
import org.chromium.chrome.test.transit.page.WebPageStation;
import org.chromium.components.bookmarks.BookmarkBarVisibilityState;
import org.chromium.components.bookmarks.BookmarkId;
import org.chromium.components.bookmarks.BookmarkItem;
import org.chromium.components.browser_ui.widget.RecyclerViewTestUtils;
import org.chromium.ui.base.DeviceFormFactor;
import org.chromium.ui.modelutil.MVCListAdapter.ListItem;
import org.chromium.ui.modelutil.MVCListAdapter.ModelList;
import org.chromium.ui.test.util.DeviceRestriction;
import org.chromium.url.GURL;

import java.util.ArrayList;
import java.util.List;
import java.util.concurrent.TimeoutException;
import java.util.concurrent.atomic.AtomicReference;

/**
 * Multi-profile integration tests for Bookmarks verifying Bookmark Manager and Bookmark Bar data
 * and visibility isolation across concurrent profile windows.
 */
@RunWith(ChromeJUnit4ClassRunner.class)
@Batch(Batch.PER_CLASS)
@MinAndroidSdkLevel(
        value = VERSION_CODES.S,
        reason = "Multi-instance singleInstancePerTask requires API 31+")
@Restriction(DeviceRestriction.RESTRICTION_TYPE_NON_AUTO)
@EnableFeatures(ChromeFeatureList.ANDROID_MULTIPROFILE)
public class MultiProfileBookmarksTest {
    private record TwoProfileWindows(
            WebPageStation firstWindow,
            Profile firstProfile,
            ChromeTabbedActivity firstActivity,
            RegularNewTabPageStation secondWindow,
            Profile secondProfile,
            ChromeTabbedActivity secondActivity) {}

    private static final String PROFILE_1_BOOKMARK_TITLE = "Profile 1 Bookmark";
    private static final String PROFILE_2_BOOKMARK_TITLE = "Profile 2 Bookmark";
    private static final String PROFILE_1_BAR_BOOKMARK_TITLE = "Profile 1 Bar";
    private static final String PROFILE_2_BAR_BOOKMARK_TITLE = "Profile 2 Bar";
    private static final GURL PROFILE_1_URL = new GURL("https://profile1.example.com/");
    private static final GURL PROFILE_2_URL = new GURL("https://profile2.example.com/");

    @Rule(order = 0)
    public FreshCtaTransitTestRule mCtaTestRule =
            ChromeTransitTestRules.freshChromeTabbedActivityRule();

    @Rule(order = 1)
    public MultiProfileCleanupRule mMultiProfileCleanupRule = new MultiProfileCleanupRule();

    private final List<BookmarkActivity> mOpenedBookmarkActivities = new ArrayList<>();
    private final List<BookmarkId> mFirstProfileBookmarksToCleanUp = new ArrayList<>();
    private Profile mFirstProfile;
    private boolean mModifiedFirstProfileBookmarkBar;

    @After
    public void tearDown() {
        closeOpenedBookmarkActivities();

        if (mModifiedFirstProfileBookmarkBar && mFirstProfile != null) {
            mModifiedFirstProfileBookmarkBar = false;
            ThreadUtils.runOnUiThreadBlocking(
                    () -> setBookmarkBarSetting(mFirstProfile, /* enabled= */ false));
        }

        if (!mFirstProfileBookmarksToCleanUp.isEmpty() && mFirstProfile != null) {
            List<BookmarkId> bookmarkIds = new ArrayList<>(mFirstProfileBookmarksToCleanUp);
            mFirstProfileBookmarksToCleanUp.clear();
            ThreadUtils.runOnUiThreadBlocking(
                    () -> {
                        BookmarkModel model = BookmarkModel.getForProfile(mFirstProfile);
                        for (BookmarkId bookmarkId : bookmarkIds) {
                            if (model.doesBookmarkExist(bookmarkId)) {
                                model.deleteBookmark(bookmarkId);
                            }
                        }
                    });
        }
    }

    @Test
    @LargeTest
    @Feature("Multi-Profile")
    public void testBookmarkManagerIsolatesBookmarksAcrossProfiles() throws TimeoutException {
        TwoProfileWindows windows = startTwoProfileWindows();
        BookmarkModel firstModel = loadBookmarkModel(windows.firstProfile());
        BookmarkModel secondModel = loadBookmarkModel(windows.secondProfile());
        mFirstProfileBookmarksToCleanUp.add(
                addMobileBookmark(firstModel, PROFILE_1_BOOKMARK_TITLE, PROFILE_1_URL));
        addMobileBookmark(secondModel, PROFILE_2_BOOKMARK_TITLE, PROFILE_2_URL);

        WebPageStation secondWebPage = windows.secondWindow().loadAboutBlank();
        BookmarkManagerCoordinator secondCoordinator = openBookmarkManager(secondWebPage);
        openMobileFolderAndWait(secondCoordinator, secondModel);
        List<String> secondTitles = getDisplayedBookmarkTitles(secondCoordinator);
        assertTrue(secondTitles.contains(PROFILE_2_BOOKMARK_TITLE));
        assertFalse(secondTitles.contains(PROFILE_1_BOOKMARK_TITLE));
        closeOpenedBookmarkActivities();

        windows.firstWindow().bringWindowToFront();
        BookmarkManagerCoordinator firstCoordinator = openBookmarkManager(windows.firstWindow());
        openMobileFolderAndWait(firstCoordinator, firstModel);
        List<String> firstTitles = getDisplayedBookmarkTitles(firstCoordinator);
        assertTrue(firstTitles.contains(PROFILE_1_BOOKMARK_TITLE));
        assertFalse(firstTitles.contains(PROFILE_2_BOOKMARK_TITLE));
    }

    @Test
    @LargeTest
    @Feature("Multi-Profile")
    @Restriction(DeviceFormFactor.TABLET_OR_DESKTOP)
    public void testBookmarkBarIsolatesBookmarksAndVisibilityAcrossProfiles()
            throws TimeoutException {
        BookmarkBarUtils.setActivityStateBookmarkBarCompatibleForTesting(/* allowed= */ true);
        TwoProfileWindows windows = startTwoProfileWindows();
        windows.secondWindow().loadAboutBlank();
        BookmarkModel firstModel = loadBookmarkModel(windows.firstProfile());
        BookmarkModel secondModel = loadBookmarkModel(windows.secondProfile());

        mFirstProfileBookmarksToCleanUp.add(
                addDesktopBookmark(firstModel, PROFILE_1_BAR_BOOKMARK_TITLE, PROFILE_1_URL));
        addDesktopBookmark(secondModel, PROFILE_2_BAR_BOOKMARK_TITLE, PROFILE_2_URL);

        mModifiedFirstProfileBookmarkBar = true;
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    setBookmarkBarSetting(windows.firstProfile(), /* enabled= */ true);
                    setBookmarkBarSetting(windows.secondProfile(), /* enabled= */ true);
                });
        waitForBookmarkBarVisibility(windows.firstActivity(), /* visible= */ true);
        waitForBookmarkBarVisibility(windows.secondActivity(), /* visible= */ true);

        List<String> firstBarTexts =
                waitForBookmarkBarText(windows.firstActivity(), PROFILE_1_BAR_BOOKMARK_TITLE);
        assertTrue(firstBarTexts.contains(PROFILE_1_BAR_BOOKMARK_TITLE));
        assertFalse(firstBarTexts.contains(PROFILE_2_BAR_BOOKMARK_TITLE));
        List<String> secondBarTexts =
                waitForBookmarkBarText(windows.secondActivity(), PROFILE_2_BAR_BOOKMARK_TITLE);
        assertTrue(secondBarTexts.contains(PROFILE_2_BAR_BOOKMARK_TITLE));
        assertFalse(secondBarTexts.contains(PROFILE_1_BAR_BOOKMARK_TITLE));

        // Hiding the Bookmark Bar in Profile 1 must not hide it in Profile 2.
        ThreadUtils.runOnUiThreadBlocking(
                () -> setBookmarkBarSetting(windows.firstProfile(), /* enabled= */ false));
        waitForBookmarkBarVisibility(windows.firstActivity(), /* visible= */ false);
        waitForBookmarkBarVisibility(windows.secondActivity(), /* visible= */ true);
    }

    private TwoProfileWindows startTwoProfileWindows() throws TimeoutException {
        WebPageStation firstWindow = mCtaTestRule.startOnBlankPage();
        Profile firstProfile = firstWindow.getOriginalProfile();
        mFirstProfile = firstProfile;
        // Finish primary partner-bookmark loading before spawning the second window so isolation
        // baselines are not blocked by crbug.com/596155181.
        loadBookmarkModel(firstProfile);
        RegularNewTabPageStation secondWindow =
                firstWindow.openNewWindowInNewProfileFast("Secondary");
        Profile secondProfile = secondWindow.getOriginalProfile();
        assertNotEquals(firstProfile, secondProfile);
        return new TwoProfileWindows(
                firstWindow,
                firstProfile,
                firstWindow.getActivity(),
                secondWindow,
                secondProfile,
                secondWindow.getActivity());
    }

    private BookmarkManagerCoordinator openBookmarkManager(WebPageStation pageStation) {
        SigninPromoCoordinator.disablePromoForTesting();
        BookmarkManagerCoordinator coordinator;
        if (pageStation.getActivity().isTablet()) {
            WebPageStation bookmarkPage =
                    pageStation.loadWebPageProgrammatically(
                            getOriginalNativeBookmarksUrl() + "folder/0");
            coordinator =
                    ThreadUtils.runOnUiThreadBlocking(
                            () ->
                                    ((BookmarkPage) bookmarkPage.getTab().getNativePage())
                                            .getManagerForTesting());
        } else {
            ChromeTabbedActivity activity = pageStation.getActivity();
            Profile profile = pageStation.getOriginalProfile();
            Instrumentation instrumentation = InstrumentationRegistry.getInstrumentation();
            ActivityMonitor monitor =
                    instrumentation.addMonitor(
                            BookmarkActivity.class.getName(),
                            /* result= */ null,
                            /* block= */ false);
            try {
                ThreadUtils.runOnUiThreadBlocking(
                        () ->
                                new BookmarkManagerOpenerImpl()
                                        .showBookmarkManager(
                                                activity,
                                                activity.getActivityTab(),
                                                profile,
                                                /* folderId= */ null));
                BookmarkActivity bookmarkActivity =
                        (BookmarkActivity)
                                instrumentation.waitForMonitorWithTimeout(
                                        monitor, CriteriaHelper.DEFAULT_MAX_TIME_TO_POLL_LONG);
                assertNotNull("Expected BookmarkActivity to start", bookmarkActivity);
                mOpenedBookmarkActivities.add(bookmarkActivity);
                AtomicReference<BookmarkManagerCoordinator> coordinatorRef =
                        new AtomicReference<>();
                CriteriaHelper.pollUiThread(
                        () -> {
                            BookmarkManagerCoordinator current =
                                    bookmarkActivity.getManagerForTesting();
                            coordinatorRef.set(current);
                            Criteria.checkThat(current, Matchers.notNullValue());
                        });
                coordinator = assertNonNull(coordinatorRef.get());
            } finally {
                instrumentation.removeMonitor(monitor);
            }
        }

        return coordinator;
    }

    private void closeOpenedBookmarkActivities() {
        for (BookmarkActivity activity : mOpenedBookmarkActivities) {
            if (!activity.isDestroyed()) {
                ApplicationTestUtils.finishActivity(activity);
            }
        }
        mOpenedBookmarkActivities.clear();
    }

    private static BookmarkModel loadBookmarkModel(Profile profile) throws TimeoutException {
        CallbackHelper helper = new CallbackHelper();
        BookmarkModel model =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> {
                            BookmarkModel m = BookmarkModel.getForProfile(profile);
                            m.finishLoadingBookmarkModel(helper::notifyCalled);
                            return m;
                        });
        helper.waitForOnly();
        return model;
    }

    private static BookmarkId addMobileBookmark(BookmarkModel model, String title, GURL url) {
        return assertNonNull(
                ThreadUtils.runOnUiThreadBlocking(
                        () ->
                                model.addBookmark(
                                        model.getMobileFolderId(), /* index= */ 0, title, url)));
    }

    private static BookmarkId addDesktopBookmark(BookmarkModel model, String title, GURL url) {
        return assertNonNull(
                ThreadUtils.runOnUiThreadBlocking(
                        () ->
                                model.addBookmark(
                                        model.getDesktopFolderId(), /* index= */ 0, title, url)));
    }

    private static void setBookmarkBarSetting(Profile profile, boolean enabled) {
        if (ChromeFeatureList.isEnabled(ChromeFeatureList.BOOKMARKS_BAR_NTP)) {
            BookmarkBarUtils.setBookmarkBarVisibilityState(
                    profile,
                    enabled
                            ? BookmarkBarVisibilityState.ALWAYS_SHOW
                            : BookmarkBarVisibilityState.ALWAYS_HIDE,
                    BookmarkBarSettingChangeOrigin.APPEARANCE_SETTINGS);
        } else if (BookmarkBarUtils.shouldUseProfileUserPrefs()) {
            BookmarkBarUtils.setUserPrefsShowBookmarksBar(
                    profile, enabled, /* fromKeyboardShortcut= */ false);
        } else {
            BookmarkBarUtils.setDevicePrefShowBookmarksBar(
                    profile, enabled, /* fromKeyboardShortcut= */ false);
        }
    }

    private static void waitForBookmarkBarVisibility(
            ChromeTabbedActivity activity, boolean visible) {
        CriteriaHelper.pollUiThread(
                () -> {
                    View view = activity.findViewById(R.id.bookmark_bar);
                    ViewStub viewStub = activity.findViewById(R.id.bookmark_bar_stub);
                    if (visible) {
                        Criteria.checkThat(view, Matchers.notNullValue());
                        Criteria.checkThat(view.getVisibility(), Matchers.is(View.VISIBLE));
                        Criteria.checkThat(view.isLaidOut(), Matchers.is(true));
                        Criteria.checkThat(viewStub, Matchers.nullValue());
                    } else if (viewStub == null) {
                        Criteria.checkThat(view, Matchers.notNullValue());
                        Criteria.checkThat(view.getVisibility(), Matchers.is(View.GONE));
                    } else {
                        Criteria.checkThat(view, Matchers.nullValue());
                    }
                });
    }

    private static List<String> waitForBookmarkBarText(
            ChromeTabbedActivity activity, String expectedTitle) {
        AtomicReference<List<String>> textsRef = new AtomicReference<>(List.of());
        CriteriaHelper.pollUiThread(
                () -> {
                    View view = activity.findViewById(R.id.bookmark_bar);
                    Criteria.checkThat(view, Matchers.notNullValue());
                    List<String> texts = new ArrayList<>();
                    collectVisibleText(view, texts);
                    Criteria.checkThat(texts, Matchers.hasItem(expectedTitle));
                    textsRef.set(texts);
                });
        return textsRef.get();
    }

    private static void collectVisibleText(View view, List<String> out) {
        if (view.getVisibility() != View.VISIBLE) return;
        if (view instanceof TextView textView) {
            CharSequence text = textView.getText();
            if (text != null && text.length() > 0) {
                out.add(text.toString());
            }
        }
        if (view instanceof ViewGroup group) {
            for (int i = 0; i < group.getChildCount(); i++) {
                collectVisibleText(group.getChildAt(i), out);
            }
        }
    }

    private static void openMobileFolderAndWait(
            BookmarkManagerCoordinator coordinator, BookmarkModel model) {
        RecyclerView recyclerView =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> {
                            coordinator
                                    .getBookmarkDelegateForTesting()
                                    .openFolder(model.getMobileFolderId());
                            return coordinator.getRecyclerViewForTesting();
                        });
        RecyclerViewTestUtils.waitForStableMvcRecyclerView(recyclerView);
    }

    private static List<String> getDisplayedBookmarkTitles(BookmarkManagerCoordinator coordinator) {
        return ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    ModelList modelList = coordinator.getModelListForTesting();
                    List<String> titles = new ArrayList<>();
                    for (ListItem item : modelList) {
                        if (!item.model.containsKey(
                                BookmarkManagerProperties.BOOKMARK_LIST_ENTRY)) {
                            continue;
                        }
                        BookmarkListEntry entry =
                                item.model.get(BookmarkManagerProperties.BOOKMARK_LIST_ENTRY);
                        BookmarkItem bookmarkItem = entry == null ? null : entry.getBookmarkItem();
                        if (bookmarkItem != null) {
                            titles.add(bookmarkItem.getTitle());
                        }
                    }
                    return titles;
                });
    }
}
