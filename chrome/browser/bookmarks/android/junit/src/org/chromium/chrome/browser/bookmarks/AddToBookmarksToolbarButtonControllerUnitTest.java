// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.bookmarks;

import static org.mockito.ArgumentMatchers.any;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import android.app.Activity;
import android.content.res.Configuration;
import android.content.res.Resources;
import android.graphics.drawable.Drawable;
import android.os.Looper;
import android.view.View;

import androidx.test.ext.junit.rules.ActivityScenarioRule;

import org.junit.After;
import org.junit.Assert;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.Captor;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.RuntimeEnvironment;
import org.robolectric.Shadows;
import org.robolectric.annotation.Config;

import org.chromium.base.supplier.NullableObservableSupplier;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.SettableNullableObservableSupplier;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.UserActionTester;
import org.chromium.chrome.browser.lifecycle.ActivityLifecycleDispatcher;
import org.chromium.chrome.browser.lifecycle.ConfigurationChangedObserver;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabObserver;
import org.chromium.chrome.browser.toolbar.optional_button.ButtonData;
import org.chromium.chrome.browser.toolbar.optional_button.ButtonDataProvider.ButtonDataObserver;
import org.chromium.components.feature_engagement.EventConstants;
import org.chromium.components.feature_engagement.Tracker;
import org.chromium.ui.base.TestActivity;

/** Unit tests for {@link AddToBookmarksToolbarButtonController} */
@RunWith(BaseRobolectricTestRunner.class)
public class AddToBookmarksToolbarButtonControllerUnitTest {

    @Rule public final MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Rule
    public ActivityScenarioRule<TestActivity> mActivityScenarioRule =
            new ActivityScenarioRule<>(TestActivity.class);

    @Mock private Tab mTab;
    @Mock private Tracker mTracker;
    @Mock private TabBookmarker mTabBookmarker;
    @Mock private BookmarkModel mBookmarkModel;
    @Mock private ActivityLifecycleDispatcher mActivityLifecycleDispatcher;
    @Mock private ButtonDataObserver mButtonDataObserver;
    @Captor private ArgumentCaptor<ConfigurationChangedObserver> mConfigurationChangedObserver;
    @Captor private ArgumentCaptor<TabObserver> mTabObserverCaptor;
    @Captor private ArgumentCaptor<BookmarkModelObserver> mBookmarkModelObserverCaptor;

    private final SettableNullableObservableSupplier<Tab> mTabSupplier =
            ObservableSuppliers.createNullable();
    private NullableObservableSupplier<BookmarkModel> mBookmarkModelSupplier;

    private UserActionTester mActionTester;

    @Before
    public void setUp() {
        mActionTester = new UserActionTester();

        mTabSupplier.set(mTab);

        when(mBookmarkModel.isBookmarkModelLoaded()).thenReturn(true);
        mBookmarkModelSupplier = ObservableSuppliers.createNonNull(mBookmarkModel);
    }

    @After
    public void tearDown() throws Exception {
        mActionTester.tearDown();
    }

    /** Sets device qualifiers and notifies the activity about configuration change. */
    private void applyQualifiers(Activity activity, String qualifiers) {
        RuntimeEnvironment.setQualifiers(qualifiers);
        Configuration configuration = Resources.getSystem().getConfiguration();
        // ChromeTabbedActivity takes care of calling onConfigurationChanged on
        // ActivityLifecycleDispatcher, but this is a TestActivity so we do it manually.
        activity.onConfigurationChanged(configuration);
        mConfigurationChangedObserver.getValue().onConfigurationChanged(configuration);
    }

    private AddToBookmarksToolbarButtonController createController(Activity activity) {
        AddToBookmarksToolbarButtonController addToBookmarksToolbarButtonController =
                new AddToBookmarksToolbarButtonController(
                        mTabSupplier,
                        activity,
                        mActivityLifecycleDispatcher,
                        () -> mTabBookmarker,
                        () -> mTracker,
                        mBookmarkModelSupplier);
        verify(mActivityLifecycleDispatcher).register(mConfigurationChangedObserver.capture());
        return addToBookmarksToolbarButtonController;
    }

    @Test
    @Config(qualifiers = "w390dp-h820dp-land")
    public void testButtonData_shownOnPhone() {
        mActivityScenarioRule
                .getScenario()
                .onActivity(
                        activity -> {
                            when(mTab.getContext()).thenReturn(activity);
                            AddToBookmarksToolbarButtonController
                                    addToBookmarksToolbarButtonController =
                                            createController(activity);
                            ButtonData buttonData = addToBookmarksToolbarButtonController.get(mTab);

                            Assert.assertTrue(buttonData.canShow());
                            Assert.assertTrue(buttonData.isEnabled());
                            Assert.assertNotNull(buttonData.getButtonSpec());

                            applyQualifiers(activity, "+port");

                            Assert.assertTrue(
                                    addToBookmarksToolbarButtonController.get(mTab).canShow());
                        });
    }

    @Test
    @Config(qualifiers = "w600dp-h820dp")
    public void testButtonData_notShownOnTablet() {
        mActivityScenarioRule
                .getScenario()
                .onActivity(
                        activity -> {
                            when(mTab.getContext()).thenReturn(activity);
                            AddToBookmarksToolbarButtonController
                                    addToBookmarksToolbarButtonController =
                                            createController(activity);
                            ButtonData buttonData = addToBookmarksToolbarButtonController.get(mTab);

                            Assert.assertFalse(buttonData.canShow());
                            applyQualifiers(activity, "+land");

                            Assert.assertFalse(buttonData.canShow());
                        });
    }

    @Test
    @Config(qualifiers = "w600dp-h820dp")
    public void testButtonData_visibilityChangesOnScreenSizeUpdate() {
        mActivityScenarioRule
                .getScenario()
                .onActivity(
                        activity -> {
                            when(mTab.getContext()).thenReturn(activity);
                            AddToBookmarksToolbarButtonController
                                    addToBookmarksToolbarButtonController =
                                            createController(activity);
                            ButtonData buttonData = addToBookmarksToolbarButtonController.get(mTab);

                            Assert.assertFalse(buttonData.canShow());
                            applyQualifiers(activity, "w390dp-h820dp");

                            Assert.assertTrue(buttonData.canShow());
                        });
    }

    @Test
    public void testOnClick() {
        mActivityScenarioRule
                .getScenario()
                .onActivity(
                        activity -> {
                            when(mTab.getContext()).thenReturn(activity);
                            AddToBookmarksToolbarButtonController
                                    addToBookmarksToolbarButtonController =
                                            createController(activity);
                            View view = new View(activity);
                            addToBookmarksToolbarButtonController.onClick(view);

                            Assert.assertEquals(
                                    1,
                                    mActionTester.getActionCount(
                                            "MobileTopToolbarAddToBookmarksButton"));
                            verify(mTracker)
                                    .notifyEvent(
                                            EventConstants
                                                    .ADAPTIVE_TOOLBAR_CUSTOMIZATION_ADD_TO_BOOKMARKS_OPENED);
                            verify(mTabBookmarker).addOrEditBookmark(mTab, view);
                        });
    }

    @Test
    public void testIconUpdate_whenTabChanges() {
        mActivityScenarioRule
                .getScenario()
                .onActivity(
                        activity -> {
                            Tab anotherTab = mock(Tab.class);
                            when(mTab.getContext()).thenReturn(activity);
                            when(anotherTab.getContext()).thenReturn(activity);
                            // Set the current tab as not bookmarked, and a second tab as
                            // bookmarked.
                            when(mBookmarkModel.hasBookmarkIdForTab(mTab)).thenReturn(false);
                            when(mBookmarkModel.hasBookmarkIdForTab(anotherTab)).thenReturn(true);
                            AddToBookmarksToolbarButtonController
                                    addToBookmarksToolbarButtonController =
                                            createController(activity);

                            addToBookmarksToolbarButtonController.addObserver(mButtonDataObserver);

                            ButtonData buttonData = addToBookmarksToolbarButtonController.get(mTab);

                            Drawable originalDrawable = buttonData.getButtonSpec().getDrawable();
                            String originalDescription =
                                    buttonData.getButtonSpec().getContentDescription();

                            // Change the active tab to the one already bookmarked.
                            mTabSupplier.set(anotherTab);

                            buttonData = addToBookmarksToolbarButtonController.get(anotherTab);

                            // The icon and description should be different.
                            Assert.assertNotEquals(
                                    originalDescription,
                                    buttonData.getButtonSpec().getContentDescription());
                            Assert.assertNotEquals(
                                    originalDrawable, buttonData.getButtonSpec().getDrawable());
                            // The provider should have notified of a change.
                            verify(mButtonDataObserver).buttonDataChanged(/* canShowHint= */ true);
                        });
    }

    @Test
    public void testIconUpdate_whenUrlChanges() {
        mActivityScenarioRule
                .getScenario()
                .onActivity(
                        activity -> {
                            when(mTab.getContext()).thenReturn(activity);
                            // Set the current tab as not bookmarked.
                            when(mBookmarkModel.hasBookmarkIdForTab(mTab)).thenReturn(false);
                            AddToBookmarksToolbarButtonController
                                    addToBookmarksToolbarButtonController =
                                            createController(activity);

                            // If an ObservableSupplier already has a value then its change callback
                            // will be called immediately as a separate task, idle the main looper
                            // to ensure all Observable suppliers raise their events.
                            Shadows.shadowOf(Looper.getMainLooper()).idle();

                            verify(mTab).addObserver(mTabObserverCaptor.capture());

                            addToBookmarksToolbarButtonController.addObserver(mButtonDataObserver);

                            ButtonData buttonData = addToBookmarksToolbarButtonController.get(mTab);

                            Drawable originalDrawable = buttonData.getButtonSpec().getDrawable();
                            String originalDescription =
                                    buttonData.getButtonSpec().getContentDescription();

                            // Set the current tab as bookmarked.
                            when(mBookmarkModel.hasBookmarkIdForTab(mTab)).thenReturn(true);
                            // Send an event notifying that the URL changed on the current tab.
                            mTabObserverCaptor.getValue().onUrlUpdated(mTab);

                            buttonData = addToBookmarksToolbarButtonController.get(mTab);

                            // The icon and description should be different.
                            Assert.assertNotEquals(
                                    originalDescription,
                                    buttonData.getButtonSpec().getContentDescription());
                            Assert.assertNotEquals(
                                    originalDrawable, buttonData.getButtonSpec().getDrawable());
                            // The provider should have notified of a change.
                            verify(mButtonDataObserver).buttonDataChanged(/* canShowHint= */ true);
                        });
    }

    @Test
    public void testIconUpdate_whenBookmarkModelChanges() {
        mActivityScenarioRule
                .getScenario()
                .onActivity(
                        activity -> {
                            when(mTab.getContext()).thenReturn(activity);
                            // Set the current tab as not bookmarked.
                            when(mBookmarkModel.hasBookmarkIdForTab(mTab)).thenReturn(false);
                            AddToBookmarksToolbarButtonController
                                    addToBookmarksToolbarButtonController =
                                            createController(activity);

                            // If an ObservableSupplier already has a value then its change callback
                            // will be called immediately as a separate task, idle the main looper
                            // to ensure all Observable suppliers raise their events.
                            Shadows.shadowOf(Looper.getMainLooper()).idle();

                            verify(mBookmarkModel)
                                    .addObserver(mBookmarkModelObserverCaptor.capture());

                            addToBookmarksToolbarButtonController.addObserver(mButtonDataObserver);

                            ButtonData buttonData = addToBookmarksToolbarButtonController.get(mTab);

                            Drawable originalDrawable = buttonData.getButtonSpec().getDrawable();
                            String originalDescription =
                                    buttonData.getButtonSpec().getContentDescription();

                            when(mBookmarkModel.hasBookmarkIdForTab(mTab)).thenReturn(true);
                            // Send and event notifying that something changed in the bookmark
                            // model.
                            mBookmarkModelObserverCaptor.getValue().bookmarkModelChanged();

                            buttonData = addToBookmarksToolbarButtonController.get(mTab);

                            // The icon and description should be different.
                            Assert.assertNotEquals(
                                    originalDescription,
                                    buttonData.getButtonSpec().getContentDescription());
                            Assert.assertNotEquals(
                                    originalDrawable, buttonData.getButtonSpec().getDrawable());
                            // The provider should have notified of a change.
                            verify(mButtonDataObserver).buttonDataChanged(/* canShowHint= */ true);
                        });
    }

    @Test
    @Config(qualifiers = "w600dp-h820dp")
    public void testRefreshBookmarkIcon_skippedOnTablet() {
        mActivityScenarioRule
                .getScenario()
                .onActivity(
                        activity -> {
                            Tab anotherTab = mock(Tab.class);
                            createController(activity);
                            Shadows.shadowOf(Looper.getMainLooper()).idle();

                            verify(mTab).addObserver(mTabObserverCaptor.capture());
                            verify(mBookmarkModel)
                                    .addObserver(mBookmarkModelObserverCaptor.capture());

                            mTabSupplier.set(anotherTab);
                            mTabObserverCaptor.getValue().onUrlUpdated(anotherTab);
                            mBookmarkModelObserverCaptor.getValue().bookmarkModelChanged();

                            verify(mBookmarkModel, never()).hasBookmarkIdForTab(any());
                        });
    }

    @Test
    @Config(qualifiers = "w600dp-h820dp")
    public void testRefreshBookmarkIcon_refreshesWhenTransitioningFromTabletToPhone() {
        mActivityScenarioRule
                .getScenario()
                .onActivity(
                        activity -> {
                            when(mTab.getContext()).thenReturn(activity);
                            when(mBookmarkModel.hasBookmarkIdForTab(mTab)).thenReturn(true);
                            AddToBookmarksToolbarButtonController controller =
                                    createController(activity);
                            Shadows.shadowOf(Looper.getMainLooper()).idle();

                            verify(mBookmarkModel, never()).hasBookmarkIdForTab(any());
                            ButtonData buttonData = controller.get(mTab);
                            Drawable originalDrawable = buttonData.getButtonSpec().getDrawable();
                            String originalDescription =
                                    buttonData.getButtonSpec().getContentDescription();

                            controller.addObserver(mButtonDataObserver);
                            applyQualifiers(activity, "w390dp-h820dp");

                            buttonData = controller.get(mTab);
                            Assert.assertTrue(buttonData.canShow());
                            verify(mBookmarkModel).hasBookmarkIdForTab(mTab);
                            Assert.assertNotEquals(
                                    originalDescription,
                                    buttonData.getButtonSpec().getContentDescription());
                            Assert.assertNotEquals(
                                    originalDrawable, buttonData.getButtonSpec().getDrawable());
                            verify(mButtonDataObserver).buttonDataChanged(/* canShowHint= */ true);
                        });
    }
}
