// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tabwindow;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotEquals;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertSame;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyBoolean;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.clearInvocations;
import static org.mockito.Mockito.doAnswer;
import static org.mockito.Mockito.doReturn;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.mockingDetails;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.spy;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import static org.chromium.build.NullUtil.assertNonNull;
import static org.chromium.chrome.browser.tabwindow.TabWindowManager.INVALID_WINDOW_ID;

import android.app.Activity;
import android.content.Context;
import android.os.Build;
import android.os.Build.VERSION_CODES;
import android.util.Pair;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.stubbing.Answer;
import org.robolectric.Robolectric;
import org.robolectric.android.controller.ActivityController;
import org.robolectric.annotation.Config;
import org.robolectric.shadows.ShadowLooper;

import org.chromium.base.ThreadUtils;
import org.chromium.base.lifetime.Destroyable;
import org.chromium.base.supplier.OneshotSupplier;
import org.chromium.base.supplier.OneshotSupplierImpl;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.RobolectricUtil;
import org.chromium.base.test.util.Feature;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileManager;
import org.chromium.chrome.browser.profiles.ProfileProvider;
import org.chromium.chrome.browser.profiles.TestProfile;
import org.chromium.chrome.browser.tab.MockTab;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabId;
import org.chromium.chrome.browser.tab_group_sync.TabGroupSyncServiceFactory;
import org.chromium.chrome.browser.tabmodel.AsyncTabParams;
import org.chromium.chrome.browser.tabmodel.AsyncTabParamsManager;
import org.chromium.chrome.browser.tabmodel.AsyncTabParamsManagerFactory;
import org.chromium.chrome.browser.tabmodel.EmptyTabModel;
import org.chromium.chrome.browser.tabmodel.MismatchedIndicesHandler;
import org.chromium.chrome.browser.tabmodel.NextTabPolicy;
import org.chromium.chrome.browser.tabmodel.NextTabPolicy.NextTabPolicySupplier;
import org.chromium.chrome.browser.tabmodel.StubTabModel;
import org.chromium.chrome.browser.tabmodel.SupportedProfileType;
import org.chromium.chrome.browser.tabmodel.TabClosureParams;
import org.chromium.chrome.browser.tabmodel.TabCreatorManager;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;
import org.chromium.chrome.browser.tabmodel.TabModelType;
import org.chromium.chrome.browser.tabmodel.TabReparentingParams;
import org.chromium.chrome.test.util.browser.tabmodel.MockTabModel;
import org.chromium.chrome.test.util.browser.tabmodel.MockTabModelSelector;
import org.chromium.components.tab_group_sync.LocalTabGroupId;
import org.chromium.components.tab_group_sync.SavedTabGroup;
import org.chromium.components.tab_group_sync.TabGroupSyncService;
import org.chromium.components.tab_groups.TabGroupId;
import org.chromium.ui.modaldialog.ModalDialogManager;

import java.util.ArrayList;
import java.util.Collections;
import java.util.HashSet;
import java.util.LinkedHashSet;
import java.util.List;
import java.util.Set;
import java.util.concurrent.TimeUnit;
import java.util.concurrent.atomic.AtomicInteger;

/**
 * Test for {@link TabWindowManagerImpl}.
 *
 * <p>Makes sure the class handles multiple {@link Activity}s requesting {@link TabModelSelector}s,
 * {@link Activity}s getting destroyed, etc.
 */
@RunWith(BaseRobolectricTestRunner.class)
public class TabWindowManagerImplUnitTest {
    private static final TabGroupId GROUP_ID = TabGroupId.generateNew();

    @Rule public final MockitoRule mMockitoRule = MockitoJUnit.rule();

    private final NextTabPolicySupplier mNextTabPolicySupplier = () -> NextTabPolicy.HIERARCHICAL;

    @Mock private ProfileProvider mProfileProvider;
    @Mock private TabCreatorManager mTabCreatorManager;
    @Mock private MismatchedIndicesHandler mMismatchedIndicesHandler0;
    @Mock private MismatchedIndicesHandler mMismatchedIndicesHandler1;
    @Mock private Profile mProfile;
    @Mock private Profile mIncognitoProfile;
    @Mock private Profile mOtherProfile;
    @Mock private TabModelSelector mArchivedTabModelSelector;
    @Mock private ModalDialogManager mModalDialogManager;
    @Mock private TabModelSelectorFactory mTabModelSelectorFactory;
    @Mock private Destroyable mDestroyable;
    @Mock private TabModelSelector mTabModelSelector;
    @Mock private TabModel mTabModel;
    @Mock private TabGroupSyncService mTabGroupSyncService;

    private final List<TabWindowManagerImpl> mCreatedManagers = new ArrayList<>();
    private OneshotSupplierImpl<ProfileProvider> mProfileProviderSupplier;
    private AsyncTabParamsManager mAsyncTabParamsManager;
    private TabWindowManagerImpl mSubject;
    private int mMaxSelectors;

    @Before
    public void setUp() {
        when(mIncognitoProfile.isOffTheRecord()).thenReturn(true);
        when(mProfile.getOriginalProfile()).thenReturn(mProfile);
        when(mProfile.getBaseName()).thenReturn("Default");
        mProfileProviderSupplier = new OneshotSupplierImpl<>();
        mProfileProviderSupplier.set(mProfileProvider);

        TabModelSelectorFactory mockTabModelSelectorFactory =
                new TabModelSelectorFactory() {
                    @Override
                    public TabModelSelector buildTabbedSelector(
                            Context context,
                            ModalDialogManager modalDialogManager,
                            OneshotSupplier<ProfileProvider> profileProviderSupplier,
                            TabCreatorManager tabCreatorManager,
                            NextTabPolicySupplier nextTabPolicySupplier,
                            @SupportedProfileType int supportedProfileType) {
                        return new MockTabModelSelector(
                                mProfile,
                                mIncognitoProfile,
                                /* tabCount= */ 0,
                                /* incognitoTabCount= */ 0,
                                /* delegate= */ null);
                    }

                    @Override
                    public Pair<TabModelSelector, Destroyable> buildHeadlessSelector(
                            @WindowId int windowId, Profile profile) {
                        return Pair.create(
                                new MockTabModelSelector(
                                        mProfile,
                                        mIncognitoProfile,
                                        /* tabCount= */ 0,
                                        /* incognitoTabCount= */ 0,
                                        /* delegate= */ null,
                                        TabModelType.HEADLESS),
                                () -> {});
                    }
                };

        mSubject = createTabWindowManager(mockTabModelSelectorFactory);
    }

    @After
    public void tearDown() {
        for (TabWindowManagerImpl manager : mCreatedManagers) {
            manager.destroy();
        }
        mCreatedManagers.clear();
    }

    private ActivityController<Activity> createActivity() {
        ActivityController<Activity> controller = Robolectric.buildActivity(Activity.class);
        controller.setup();
        return controller;
    }

    private void destroyActivity(ActivityController<Activity> controller) {
        controller.destroy();
    }

    private MockTabModelSelector requestMockSelector(Activity activity, @WindowId int windowId) {
        return (MockTabModelSelector)
                assertNonNull(
                                mSubject.requestSelector(
                                        activity,
                                        mModalDialogManager,
                                        mProfileProviderSupplier,
                                        mTabCreatorManager,
                                        mNextTabPolicySupplier,
                                        windowId == 0
                                                ? mMismatchedIndicesHandler0
                                                : mMismatchedIndicesHandler1,
                                        windowId,
                                        SupportedProfileType.MIXED))
                        .second;
    }

    private Pair<ActivityController<Activity>, MockTabModelSelector> requestMockSelector(
            @WindowId int windowId) {
        ActivityController<Activity> activityController = createActivity();
        return Pair.create(
                activityController, requestMockSelector(activityController.get(), windowId));
    }

    private TabWindowManagerImpl createTabWindowManager(
            TabModelSelectorFactory tabModelSelectorFactory) {
        return ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mAsyncTabParamsManager =
                            AsyncTabParamsManagerFactory.createAsyncTabParamsManager();
                    mMaxSelectors =
                            (Build.VERSION.SDK_INT >= VERSION_CODES.S
                                    ? TabWindowManager.MAX_SELECTORS_S
                                    : TabWindowManager.MAX_SELECTORS_LEGACY);
                    TabWindowManagerImpl manager =
                            (TabWindowManagerImpl)
                                    TabWindowManagerFactory.createInstance(
                                            tabModelSelectorFactory,
                                            mAsyncTabParamsManager,
                                            mMaxSelectors);
                    mCreatedManagers.add(manager);
                    return manager;
                });
    }

    /** Test that a single {@link Activity} can request a {@link TabModelSelector}. */
    @Test
    @Feature({"Multiwindow"})
    public void testSingleActivity() {
        ActivityController<Activity> activityController0 = createActivity();
        Activity activity0 = activityController0.get();
        Pair<@WindowId Integer, TabModelSelector> assignment0 =
                mSubject.requestSelector(
                        activity0,
                        mModalDialogManager,
                        mProfileProviderSupplier,
                        mTabCreatorManager,
                        mNextTabPolicySupplier,
                        mMismatchedIndicesHandler0,
                        0,
                        SupportedProfileType.MIXED);

        assertEquals(0, assignment0.first.intValue());
        TabModelSelector selector0 = assignment0.second;
        assertNotNull("Was not able to build the TabModelSelector", selector0);
        assertEquals("Unexpected window id", 0, mSubject.getIdForWindow(activity0));

        destroyActivity(activityController0);
    }

    /** Test that two {@link Activity}s can request different {@link TabModelSelector}s. */
    @Test
    @Feature({"Multiwindow"})
    public void testMultipleActivities() {
        assertTrue("Not enough selectors", mMaxSelectors >= 2);

        ActivityController<Activity> activityController0 = createActivity();
        Activity activity0 = activityController0.get();
        ActivityController<Activity> activityController1 = createActivity();
        Activity activity1 = activityController1.get();
        Pair<@WindowId Integer, TabModelSelector> assignment0 =
                mSubject.requestSelector(
                        activity0,
                        mModalDialogManager,
                        mProfileProviderSupplier,
                        mTabCreatorManager,
                        mNextTabPolicySupplier,
                        mMismatchedIndicesHandler0,
                        0,
                        SupportedProfileType.MIXED);
        Pair<@WindowId Integer, TabModelSelector> assignment1 =
                mSubject.requestSelector(
                        activity1,
                        mModalDialogManager,
                        mProfileProviderSupplier,
                        mTabCreatorManager,
                        mNextTabPolicySupplier,
                        mMismatchedIndicesHandler1,
                        1,
                        SupportedProfileType.MIXED);

        assertEquals(0, assignment0.first.intValue());
        assertEquals(1, assignment1.first.intValue());
        assertNotNull("Was not able to build the TabModelSelector", assignment0.second);
        assertNotNull("Was not able to build the TabModelSelector", assignment1.second);
        assertEquals("Unexpected window id", 0, mSubject.getIdForWindow(activity0));
        assertEquals("Unexpected window id", 1, mSubject.getIdForWindow(activity1));

        destroyActivity(activityController0);
        destroyActivity(activityController1);
    }

    /**
     * Test that trying to have too many {@link Activity}s requesting {@link TabModelSelector}s is
     * properly capped and returns {@code null}.
     */
    @Test
    @Feature({"Multiwindow"})
    public void testTooManyActivities() {
        List<ActivityController<Activity>> activityControllerList = new ArrayList<>();
        for (int i = 0; i < mMaxSelectors; i++) {
            ActivityController<Activity> c = createActivity();
            activityControllerList.add(c);
            assertNotNull(
                    "Could not build selector",
                    mSubject.requestSelector(
                            c.get(),
                            mModalDialogManager,
                            mProfileProviderSupplier,
                            mTabCreatorManager,
                            mNextTabPolicySupplier,
                            mMismatchedIndicesHandler0,
                            0,
                            SupportedProfileType.MIXED));
        }

        ActivityController<Activity> activityController = createActivity();
        activityControllerList.add(activityController);
        assertNull(
                "Built selectors past the max number supported",
                mSubject.requestSelector(
                        activityController.get(),
                        mModalDialogManager,
                        mProfileProviderSupplier,
                        mTabCreatorManager,
                        mNextTabPolicySupplier,
                        mMismatchedIndicesHandler0,
                        0,
                        SupportedProfileType.MIXED));

        for (ActivityController<Activity> c : activityControllerList) {
            destroyActivity(c);
        }
    }

    /**
     * Test that requesting the same {@link TabModelSelector} window id will fall back and return a
     * model for a different available window id instead. In this case, a higher window id (0 -> 1).
     */
    @Test
    @Feature({"Multiwindow"})
    public void testWindowIdFallback() {
        assertTrue("Not enough selectors", mMaxSelectors >= 2);

        ActivityController<Activity> activityController0 = createActivity();
        Activity activity0 = activityController0.get();
        ActivityController<Activity> activityController1 = createActivity();
        Activity activity1 = activityController1.get();
        Pair<@WindowId Integer, TabModelSelector> assignment0 =
                mSubject.requestSelector(
                        activity0,
                        mModalDialogManager,
                        mProfileProviderSupplier,
                        mTabCreatorManager,
                        mNextTabPolicySupplier,
                        mMismatchedIndicesHandler0,
                        0,
                        SupportedProfileType.MIXED);
        // Request 0 again, but should get 1 instead.
        Pair<@WindowId Integer, TabModelSelector> assignment1 =
                mSubject.requestSelector(
                        activity1,
                        mModalDialogManager,
                        mProfileProviderSupplier,
                        mTabCreatorManager,
                        mNextTabPolicySupplier,
                        mMismatchedIndicesHandler1,
                        0,
                        SupportedProfileType.MIXED);

        assertEquals(0, assignment0.first.intValue());
        assertEquals(1, assignment1.first.intValue());
        assertNotNull("Was not able to build the TabModelSelector", assignment0.second);
        assertNotNull("Was not able to build the TabModelSelector", assignment1.second);
        assertEquals("Unexpected window id", 0, mSubject.getIdForWindow(activity0));
        assertEquals("Unexpected window id", 1, mSubject.getIdForWindow(activity1));

        destroyActivity(activityController0);
        destroyActivity(activityController1);
    }

    /**
     * Test that requesting the same {@link TabModelSelector} window id will fall back and return a
     * model for a different available window id instead. In this case, a lower window id (2 -> 0).
     */
    @Test
    @Feature({"Multiwindow"})
    public void testWindowIdFallback2() {
        assertTrue("Not enough selectors", mMaxSelectors >= 3);

        ActivityController<Activity> activityController0 = createActivity();
        Activity activity0 = activityController0.get();
        ActivityController<Activity> activityController1 = createActivity();
        Activity activity1 = activityController1.get();
        Pair<@WindowId Integer, TabModelSelector> assignment0 =
                mSubject.requestSelector(
                        activity0,
                        mModalDialogManager,
                        mProfileProviderSupplier,
                        mTabCreatorManager,
                        mNextTabPolicySupplier,
                        mMismatchedIndicesHandler0,
                        2,
                        SupportedProfileType.MIXED);
        // Request 2 again, but should get 0 instead.
        Pair<@WindowId Integer, TabModelSelector> assignment1 =
                mSubject.requestSelector(
                        activity1,
                        mModalDialogManager,
                        mProfileProviderSupplier,
                        mTabCreatorManager,
                        mNextTabPolicySupplier,
                        mMismatchedIndicesHandler1,
                        2,
                        SupportedProfileType.MIXED);

        assertEquals(2, assignment0.first.intValue());
        assertEquals(0, assignment1.first.intValue());
        assertNotNull("Was not able to build the TabModelSelector", assignment0.second);
        assertNotNull("Was not able to build the TabModelSelector", assignment1.second);
        assertEquals("Unexpected window id", 2, mSubject.getIdForWindow(activity0));
        assertEquals("Unexpected window id", 0, mSubject.getIdForWindow(activity1));

        destroyActivity(activityController0);
        destroyActivity(activityController1);
    }

    /**
     * Test that a destroyed {@link Activity} properly gets removed from {@link
     * TabWindowManagerImpl}.
     */
    @Test
    @Feature({"Multiwindow"})
    public void testActivityDeathRemovesSingle() {
        ActivityController<Activity> activityController0 = createActivity();
        Activity activity0 = activityController0.get();
        Pair<@WindowId Integer, TabModelSelector> assignment0 =
                mSubject.requestSelector(
                        activity0,
                        mModalDialogManager,
                        mProfileProviderSupplier,
                        mTabCreatorManager,
                        mNextTabPolicySupplier,
                        mMismatchedIndicesHandler0,
                        0,
                        SupportedProfileType.MIXED);

        assertEquals(0, assignment0.first.intValue());
        assertNotNull("Was not able to build the TabModelSelector", assignment0.second);
        assertEquals("Unexpected window id", 0, mSubject.getIdForWindow(activity0));

        destroyActivity(activityController0);

        assertEquals("Still found model", INVALID_WINDOW_ID, mSubject.getIdForWindow(activity0));
    }

    /**
     * Test that an {@link Activity} requesting an window id that was previously assigned to a
     * destroyed {@link Activity} can take that {@link TabModelSelector}.
     */
    @Test
    @Feature({"Multiwindow"})
    public void testActivityDeathLetsModelReassign() {
        ActivityController<Activity> activityController0 = createActivity();
        Activity activity0 = activityController0.get();
        Pair<@WindowId Integer, TabModelSelector> assignment0 =
                mSubject.requestSelector(
                        activity0,
                        mModalDialogManager,
                        mProfileProviderSupplier,
                        mTabCreatorManager,
                        mNextTabPolicySupplier,
                        mMismatchedIndicesHandler0,
                        0,
                        SupportedProfileType.MIXED);

        assertEquals(0, assignment0.first.intValue());
        assertNotNull("Was not able to build the TabModelSelector", assignment0.second);
        assertEquals("Unexpected window id", 0, mSubject.getIdForWindow(activity0));

        destroyActivity(activityController0);

        assertEquals("Still found model", INVALID_WINDOW_ID, mSubject.getIdForWindow(activity0));

        ActivityController<Activity> activityController1 = createActivity();
        Activity activity1 = activityController1.get();
        Pair<@WindowId Integer, TabModelSelector> assignment1 =
                mSubject.requestSelector(
                        activity1,
                        mModalDialogManager,
                        mProfileProviderSupplier,
                        mTabCreatorManager,
                        mNextTabPolicySupplier,
                        mMismatchedIndicesHandler1,
                        0,
                        SupportedProfileType.MIXED);

        assertEquals(0, assignment1.first.intValue());
        assertNotNull("Was not able to build the TabModelSelector", assignment1.second);
        assertEquals("Unexpected window id", 0, mSubject.getIdForWindow(activity1));

        destroyActivity(activityController1);
    }

    /**
     * Test that an {@link Activity} requesting an window id that was previously assigned to a
     * destroyed {@link Activity} can take that {@link TabModelSelector} when there are other {@link
     * Activity}s assigned {@link TabModelSelector}s.
     */
    @Test
    @Feature({"Multiwindow"})
    public void testActivityDeathWithMultipleActivities() {
        assertTrue("Not enough selectors", mMaxSelectors >= 2);

        ActivityController<Activity> activityController0 = createActivity();
        Activity activity0 = activityController0.get();
        ActivityController<Activity> activityController1 = createActivity();
        Activity activity1 = activityController1.get();
        Pair<@WindowId Integer, TabModelSelector> assignment0 =
                mSubject.requestSelector(
                        activity0,
                        mModalDialogManager,
                        mProfileProviderSupplier,
                        mTabCreatorManager,
                        mNextTabPolicySupplier,
                        mMismatchedIndicesHandler0,
                        0,
                        SupportedProfileType.MIXED);
        Pair<@WindowId Integer, TabModelSelector> assignment1 =
                mSubject.requestSelector(
                        activity1,
                        mModalDialogManager,
                        mProfileProviderSupplier,
                        mTabCreatorManager,
                        mNextTabPolicySupplier,
                        mMismatchedIndicesHandler1,
                        1,
                        SupportedProfileType.MIXED);

        assertEquals(0, assignment0.first.intValue());
        assertEquals(1, assignment1.first.intValue());
        assertNotNull("Was not able to build the TabModelSelector", assignment0.second);
        assertNotNull("Was not able to build the TabModelSelector", assignment1.second);
        assertEquals("Unexpected window id", 0, mSubject.getIdForWindow(activity0));
        assertEquals("Unexpected window id", 1, mSubject.getIdForWindow(activity1));

        destroyActivity(activityController1);

        assertEquals("Still found model", INVALID_WINDOW_ID, mSubject.getIdForWindow(activity1));

        ActivityController<Activity> activityController2 = createActivity();
        Activity activity2 = activityController2.get();
        MismatchedIndicesHandler handler = mock(MismatchedIndicesHandler.class);
        Pair<@WindowId Integer, TabModelSelector> assignment2 =
                mSubject.requestSelector(
                        activity2,
                        mModalDialogManager,
                        mProfileProviderSupplier,
                        mTabCreatorManager,
                        mNextTabPolicySupplier,
                        handler,
                        1,
                        SupportedProfileType.MIXED);

        assertEquals(1, assignment2.first.intValue());
        assertNotNull("Was not able to build the TabModelSelector", assignment2.second);
        assertEquals("Unexpected window id", 0, mSubject.getIdForWindow(activity0));
        assertEquals("Unexpected window id", 1, mSubject.getIdForWindow(activity2));

        destroyActivity(activityController0);
        destroyActivity(activityController2);
    }

    /** Tests that tabExistsInAnySelector() functions properly. */
    @Test
    @Feature({"Multiwindow"})
    public void testTabExistsInAnySelector() {
        ActivityController<Activity> activityController0 = createActivity();
        Activity activity0 = activityController0.get();
        ActivityController<Activity> activityController1 = createActivity();
        Activity activity1 = activityController1.get();
        Pair<@WindowId Integer, TabModelSelector> assignment0 =
                mSubject.requestSelector(
                        activity0,
                        mModalDialogManager,
                        mProfileProviderSupplier,
                        mTabCreatorManager,
                        mNextTabPolicySupplier,
                        mMismatchedIndicesHandler0,
                        0,
                        SupportedProfileType.MIXED);
        Pair<@WindowId Integer, TabModelSelector> assignment1 =
                mSubject.requestSelector(
                        activity1,
                        mModalDialogManager,
                        mProfileProviderSupplier,
                        mTabCreatorManager,
                        mNextTabPolicySupplier,
                        mMismatchedIndicesHandler1,
                        1,
                        SupportedProfileType.MIXED);
        MockTabModelSelector selector0 = (MockTabModelSelector) assignment0.second;
        MockTabModelSelector selector1 = (MockTabModelSelector) assignment1.second;
        Tab tab1 = selector0.addMockTab();
        Tab tab2 = selector1.addMockIncognitoTab();

        assertNull(mSubject.getTabById(tab1.getId() - 1));
        assertNotNull(mSubject.getTabById(tab1.getId()));
        assertNotNull(mSubject.getTabById(tab2.getId()));
        assertNull(mSubject.getTabById(tab2.getId() + 1));

        mAsyncTabParamsManager.getAsyncTabParams().clear();
        final @TabId int asyncTabId = 123;
        final TabReparentingParams placeholderParams =
                new TabReparentingParams(
                        new MockTab(0, mProfile),
                        /* sourceSelector= */ null,
                        /* shouldReload= */ false,
                        /* finalizeCallback= */ null,
                        /* recreationToken= */ AsyncTabParams.NO_RECREATION_TOKEN);
        assertNull(mSubject.getTabById(asyncTabId));
        mAsyncTabParamsManager.add(asyncTabId, placeholderParams);
        try {
            assertNotNull(mSubject.getTabById(asyncTabId));
        } finally {
            mAsyncTabParamsManager.getAsyncTabParams().clear();
        }

        destroyActivity(activityController0);
        destroyActivity(activityController1);
    }

    /** Tests that getTabById() functions properly. */
    @Test
    @Feature({"Multiwindow"})
    public void testGetTabById() {
        ActivityController<Activity> activityController0 = createActivity();
        Activity activity0 = activityController0.get();
        ActivityController<Activity> activityController1 = createActivity();
        Activity activity1 = activityController1.get();
        Pair<@WindowId Integer, TabModelSelector> assignment0 =
                mSubject.requestSelector(
                        activity0,
                        mModalDialogManager,
                        mProfileProviderSupplier,
                        mTabCreatorManager,
                        mNextTabPolicySupplier,
                        mMismatchedIndicesHandler0,
                        0,
                        SupportedProfileType.MIXED);
        Pair<@WindowId Integer, TabModelSelector> assignment1 =
                mSubject.requestSelector(
                        activity1,
                        mModalDialogManager,
                        mProfileProviderSupplier,
                        mTabCreatorManager,
                        mNextTabPolicySupplier,
                        mMismatchedIndicesHandler1,
                        1,
                        SupportedProfileType.MIXED);
        MockTabModelSelector selector0 = (MockTabModelSelector) assignment0.second;
        MockTabModelSelector selector1 = (MockTabModelSelector) assignment1.second;
        Tab tab1 = selector0.addMockTab();
        Tab tab2 = selector1.addMockIncognitoTab();

        assertNull(mSubject.getTabById(tab1.getId() - 1));
        assertNotNull(mSubject.getTabById(tab1.getId()));
        assertNotNull(mSubject.getTabById(tab2.getId()));
        assertNull(mSubject.getTabById(tab2.getId() + 1));

        mAsyncTabParamsManager.getAsyncTabParams().clear();
        final @TabId int asyncTabId = 123;
        final TabReparentingParams placeholderParams =
                new TabReparentingParams(
                        new MockTab(0, mProfile),
                        /* sourceSelector= */ null,
                        /* shouldReload= */ false,
                        /* finalizeCallback= */ null,
                        /* recreationToken= */ AsyncTabParams.NO_RECREATION_TOKEN);
        assertNull(mSubject.getTabById(asyncTabId));
        mAsyncTabParamsManager.add(asyncTabId, placeholderParams);
        try {
            assertNotNull(mSubject.getTabById(asyncTabId));
        } finally {
            mAsyncTabParamsManager.getAsyncTabParams().clear();
        }

        destroyActivity(activityController0);
        destroyActivity(activityController1);
    }

    /** Tests that profile-scoped getTabById() functions properly for tabbed windows. */
    @Test
    @Feature({"Multiwindow"})
    public void testForProfile_getTabById_tabbedWindows() {
        Pair<ActivityController<Activity>, MockTabModelSelector> window0 = requestMockSelector(0);
        Pair<ActivityController<Activity>, MockTabModelSelector> window1 = requestMockSelector(1);
        MockTabModelSelector selector0 = window0.second;
        MockTabModelSelector selector1 = window1.second;
        selector1.initializeTabModels(
                new MockTabModel(mProfile, /* delegate= */ null),
                EmptyTabModel.getInstance(/* isIncognito= */ true));

        Tab tab1 = selector0.addMockTab();
        Tab incognitoTab = selector0.addMockIncognitoTab();

        ProfileTabWindowLookup profileLookup = mSubject.forProfile(mProfile);
        ProfileTabWindowLookup incognitoLookup = mSubject.forProfile(mIncognitoProfile);
        ProfileTabWindowLookup otherProfileLookup = mSubject.forProfile(mOtherProfile);

        assertEquals(tab1, profileLookup.getTabById(tab1.getId()));
        assertEquals(incognitoTab, incognitoLookup.getTabById(incognitoTab.getId()));
        assertNull(incognitoLookup.getTabById(tab1.getId()));
        assertNull(profileLookup.getTabById(incognitoTab.getId()));
        assertNull(otherProfileLookup.getTabById(tab1.getId()));
        assertNull(incognitoLookup.getTabById(incognitoTab.getId() + 1));

        destroyActivity(window0.first);
        destroyActivity(window1.first);
    }

    /** Tests that profile-scoped getTabById() functions properly for custom tabs. */
    @Test
    @Feature({"Multiwindow"})
    public void testForProfile_getTabById_customTabs() {
        MockTabModelSelector customSelector =
                new MockTabModelSelector(
                        mProfile,
                        mIncognitoProfile,
                        /* tabCount= */ 0,
                        /* incognitoTabCount= */ 0,
                        /* delegate= */ null);
        mSubject.registerCustomTabsTabModelSelector(/* taskId= */ 123, customSelector);
        Tab customTab = customSelector.addMockTab();
        ((MockTab) customTab).setIsCustomTab(true);

        assertEquals(customTab, mSubject.forProfile(mProfile).getTabById(customTab.getId()));
        assertNull(mSubject.forProfile(mIncognitoProfile).getTabById(customTab.getId()));
        assertNull(mSubject.forProfile(mOtherProfile).getTabById(customTab.getId()));
        mSubject.unregisterCustomTabsTabModelSelector(customSelector);
    }

    /** Tests that profile-scoped getTabById() functions properly for archived tabs. */
    @Test
    @Feature({"Multiwindow"})
    public void testForProfile_getTabById_archivedTabs() {
        ProfileTabWindowLookup profileLookup = mSubject.forProfile(mProfile);
        ProfileTabWindowLookup incognitoLookup = mSubject.forProfile(mIncognitoProfile);
        ProfileTabWindowLookup otherProfileLookup = mSubject.forProfile(mOtherProfile);

        MockTabModelSelector archivedSelector =
                new MockTabModelSelector(
                        mProfile,
                        mIncognitoProfile,
                        /* tabCount= */ 0,
                        /* incognitoTabCount= */ 0,
                        /* delegate= */ null,
                        TabModelType.ARCHIVED);
        mSubject.setArchivedTabModelSelector(archivedSelector);
        Tab archivedTab = archivedSelector.addMockTab();
        assertEquals(archivedTab, profileLookup.getTabById(archivedTab.getId()));
        assertNull(incognitoLookup.getTabById(archivedTab.getId()));
        assertNull(otherProfileLookup.getTabById(archivedTab.getId()));

        MockTabModelSelector otherArchivedSelector =
                new MockTabModelSelector(
                        mOtherProfile,
                        mIncognitoProfile,
                        /* tabCount= */ 0,
                        /* incognitoTabCount= */ 0,
                        /* delegate= */ null,
                        TabModelType.ARCHIVED);
        mSubject.setArchivedTabModelSelector(otherArchivedSelector);
        Tab otherArchivedTab = otherArchivedSelector.addMockTab();
        assertNull(profileLookup.getTabById(otherArchivedTab.getId()));
        assertEquals(otherArchivedTab, otherProfileLookup.getTabById(otherArchivedTab.getId()));
        mSubject.setArchivedTabModelSelector(null);
    }

    /** Tests that profile-scoped getTabById() functions properly for async reparenting tabs. */
    @Test
    @Feature({"Multiwindow"})
    public void testForProfile_getTabById_asyncReparentingTabs() {
        ProfileTabWindowLookup profileLookup = mSubject.forProfile(mProfile);
        ProfileTabWindowLookup incognitoLookup = mSubject.forProfile(mIncognitoProfile);
        ProfileTabWindowLookup otherProfileLookup = mSubject.forProfile(mOtherProfile);

        MockTabModelSelector archivedSelector =
                new MockTabModelSelector(
                        mProfile,
                        mIncognitoProfile,
                        /* tabCount= */ 0,
                        /* incognitoTabCount= */ 0,
                        /* delegate= */ null,
                        TabModelType.ARCHIVED);
        mSubject.setArchivedTabModelSelector(archivedSelector);
        Tab archivedTab = archivedSelector.addMockTab();

        final @TabId int asyncTabId = 123;
        Tab asyncTab = new MockTab(asyncTabId, mProfile);
        final TabReparentingParams placeholderParams =
                new TabReparentingParams(
                        asyncTab,
                        /* sourceSelector= */ null,
                        /* shouldReload= */ false,
                        /* finalizeCallback= */ null,
                        /* recreationToken= */ AsyncTabParams.NO_RECREATION_TOKEN);
        assertNull(profileLookup.getTabById(asyncTabId));
        mAsyncTabParamsManager.add(asyncTabId, placeholderParams);
        // Mismatched async reparenting entry at archivedTab's ID falls through to archived tab.
        mAsyncTabParamsManager.add(
                archivedTab.getId(),
                new TabReparentingParams(
                        new MockTab(archivedTab.getId(), mOtherProfile),
                        /* sourceSelector= */ null,
                        /* shouldReload= */ false,
                        /* finalizeCallback= */ null,
                        /* recreationToken= */ AsyncTabParams.NO_RECREATION_TOKEN));
        assertEquals(asyncTab, profileLookup.getTabById(asyncTabId));
        assertNull(incognitoLookup.getTabById(asyncTabId));
        assertNull(otherProfileLookup.getTabById(asyncTabId));
        assertEquals(archivedTab, profileLookup.getTabById(archivedTab.getId()));
        mSubject.setArchivedTabModelSelector(null);
    }

    /** Tests that window- and profile-scoped getTabById() functions properly. */
    @Test
    @Feature({"Multiwindow"})
    public void testForProfile_getTabByIdWithWindowId() {
        Pair<ActivityController<Activity>, MockTabModelSelector> window0 = requestMockSelector(0);
        Pair<ActivityController<Activity>, MockTabModelSelector> window1 = requestMockSelector(1);
        MockTabModelSelector selector0 = window0.second;
        MockTabModelSelector selector1 = window1.second;
        Tab tab0 = selector0.addMockTab();
        Tab incognitoTab0 = selector0.addMockIncognitoTab();
        Tab tab1 = selector1.addMockTab();

        ProfileTabWindowLookup profileLookup = mSubject.forProfile(mProfile);
        ProfileTabWindowLookup incognitoLookup = mSubject.forProfile(mIncognitoProfile);
        ProfileTabWindowLookup otherProfileLookup = mSubject.forProfile(mOtherProfile);

        assertEquals(tab0, profileLookup.getTabById(tab0.getId(), 0));
        assertEquals(incognitoTab0, incognitoLookup.getTabById(incognitoTab0.getId(), 0));
        assertEquals(tab1, profileLookup.getTabById(tab1.getId(), 1));

        // Wrong window ID.
        assertNull(profileLookup.getTabById(tab0.getId(), 1));
        assertNull(profileLookup.getTabById(tab1.getId(), 0));
        assertNull(profileLookup.getTabById(tab0.getId(), 99));

        // Wrong profile.
        assertNull(incognitoLookup.getTabById(tab0.getId(), 0));
        assertNull(profileLookup.getTabById(incognitoTab0.getId(), 0));
        assertNull(otherProfileLookup.getTabById(tab0.getId(), 0));

        // Empty incognito model (getProfile() == null) returns null without throwing.
        selector1.initializeTabModels(
                new MockTabModel(mProfile, /* delegate= */ null),
                EmptyTabModel.getInstance(/* isIncognito= */ true));
        assertNull(incognitoLookup.getTabById(incognitoTab0.getId(), 1));

        destroyActivity(window0.first);
        destroyActivity(window1.first);
    }

    /** Tests that getTabById() and other lookups function properly for custom tabs. */
    @Test
    public void testCustomTabsLookups() {
        MockTabModelSelector customSelector =
                new MockTabModelSelector(
                        /* profile= */ mProfile,
                        /* incognitoProfile= */ mIncognitoProfile,
                        /* tabCount= */ 0,
                        /* incognitoTabCount= */ 0,
                        /* delegate= */ null);
        mSubject.registerCustomTabsTabModelSelector(
                /* taskId= */ 123, /* selector= */ customSelector);

        Tab tab = customSelector.addMockTab();
        ((MockTab) tab).setIsCustomTab(true);
        Tab incognitoTab = customSelector.addMockIncognitoTab();
        ((MockTab) incognitoTab).setIsCustomTab(true);

        // Test getTabById.
        assertEquals(tab, mSubject.getTabById(tab.getId()));
        assertEquals(incognitoTab, mSubject.getTabById(incognitoTab.getId()));

        // Test getTabModelForTab.
        assertEquals(
                customSelector.getModel(/* incognito= */ false), mSubject.getTabModelForTab(tab));
        assertEquals(
                customSelector.getModel(/* incognito= */ true),
                mSubject.getTabModelForTab(incognitoTab));

        // Test getIncognitoTabCount.
        assertEquals(1, mSubject.getIncognitoTabCount());

        // Test getTabWindowInfoById.
        TabWindowInfo info = mSubject.getTabWindowInfoById(tab.getId());
        assertNotNull(info);
        assertEquals(tab, info.tab);
        assertEquals(customSelector, info.tabModelSelector);
        assertEquals(INVALID_WINDOW_ID, info.windowId);
        assertEquals(TabWindowInfo.TabWindowType.CUSTOM, info.type);

        mSubject.unregisterCustomTabsTabModelSelector(customSelector);
        assertNull(mSubject.getTabById(tab.getId()));
        assertEquals(0, mSubject.getIncognitoTabCount());
    }

    /** Tests that getTabById() and other lookups function properly for archived tabs. */
    @Test
    public void testArchivedTabsLookups() {
        MockTabModelSelector archivedSelector =
                new MockTabModelSelector(
                        /* profile= */ mProfile,
                        /* incognitoProfile= */ mIncognitoProfile,
                        /* tabCount= */ 0,
                        /* incognitoTabCount= */ 0,
                        /* delegate= */ null,
                        TabModelType.ARCHIVED);
        mSubject.setArchivedTabModelSelector(archivedSelector);

        Tab tab = archivedSelector.addMockTab();

        // Test getTabById.
        assertEquals(tab, mSubject.getTabById(tab.getId()));

        // Test getTabModelForTab.
        assertEquals(
                archivedSelector.getModel(/* incognito= */ false), mSubject.getTabModelForTab(tab));

        // Test getTabWindowInfoById.
        TabWindowInfo info = mSubject.getTabWindowInfoById(tab.getId());
        assertNotNull(info);
        assertEquals(tab, info.tab);
        assertEquals(archivedSelector, info.tabModelSelector);
        assertEquals(INVALID_WINDOW_ID, info.windowId);
        assertEquals(TabWindowInfo.TabWindowType.ARCHIVED, info.type);

        mSubject.setArchivedTabModelSelector(null);
        assertNull(mSubject.getTabById(tab.getId()));
    }

    /** Tests that getTabModelForTab(...) functions properly. */
    @Test
    @Feature({"Multiwindow"})
    public void getTabModelForTab() {
        ActivityController<Activity> activityController0 = createActivity();
        Activity activity0 = activityController0.get();
        ActivityController<Activity> activityController1 = createActivity();
        Activity activity1 = activityController1.get();
        Pair<@WindowId Integer, TabModelSelector> assignment0 =
                mSubject.requestSelector(
                        activity0,
                        mModalDialogManager,
                        mProfileProviderSupplier,
                        mTabCreatorManager,
                        mNextTabPolicySupplier,
                        mMismatchedIndicesHandler0,
                        0,
                        SupportedProfileType.MIXED);
        Pair<@WindowId Integer, TabModelSelector> assignment1 =
                mSubject.requestSelector(
                        activity1,
                        mModalDialogManager,
                        mProfileProviderSupplier,
                        mTabCreatorManager,
                        mNextTabPolicySupplier,
                        mMismatchedIndicesHandler1,
                        1,
                        SupportedProfileType.MIXED);
        MockTabModelSelector selector0 = (MockTabModelSelector) assignment0.second;
        MockTabModelSelector selector1 = (MockTabModelSelector) assignment1.second;
        Tab tab1 = selector0.addMockTab();
        Tab tab2 = selector1.addMockTab();
        Tab tab3 = selector0.addMockIncognitoTab();
        Tab tab4 = selector1.addMockIncognitoTab();

        assertEquals(selector0.getModel(/* incognito= */ false), mSubject.getTabModelForTab(tab1));
        assertEquals(selector1.getModel(/* incognito= */ false), mSubject.getTabModelForTab(tab2));
        assertEquals(selector0.getModel(/* incognito= */ true), mSubject.getTabModelForTab(tab3));
        assertEquals(selector1.getModel(/* incognito= */ true), mSubject.getTabModelForTab(tab4));

        destroyActivity(activityController0);
        destroyActivity(activityController1);
    }

    @Test
    @Feature({"Multiwindow"})
    public void testGetWindowIdForSelector() {
        ActivityController<Activity> activityController0 = createActivity();
        Activity activity0 = activityController0.get();
        Pair<@WindowId Integer, TabModelSelector> assignment0 =
                mSubject.requestSelector(
                        activity0,
                        mModalDialogManager,
                        mProfileProviderSupplier,
                        mTabCreatorManager,
                        mNextTabPolicySupplier,
                        mMismatchedIndicesHandler0,
                        0,
                        SupportedProfileType.MIXED);

        TabModelSelector selector0 = assignment0.second;
        assertEquals(0, mSubject.getWindowIdForSelector(selector0));

        // Test with a selector that is not associated with any window.
        TabModelSelector unassociatedSelector =
                new MockTabModelSelector(mProfile, mIncognitoProfile, 0, 0, null);
        assertEquals(INVALID_WINDOW_ID, mSubject.getWindowIdForSelector(unassociatedSelector));

        // Test with multiple selectors.
        ActivityController<Activity> activityController1 = createActivity();
        Activity activity1 = activityController1.get();
        Pair<@WindowId Integer, TabModelSelector> assignment1 =
                mSubject.requestSelector(
                        activity1,
                        mModalDialogManager,
                        mProfileProviderSupplier,
                        mTabCreatorManager,
                        mNextTabPolicySupplier,
                        mMismatchedIndicesHandler1,
                        1,
                        SupportedProfileType.MIXED);
        TabModelSelector selector1 = assignment1.second;
        assertEquals(0, mSubject.getWindowIdForSelector(selector0));
        assertEquals(1, mSubject.getWindowIdForSelector(selector1));

        // Test after destroying an activity.
        destroyActivity(activityController0);
        assertEquals(INVALID_WINDOW_ID, mSubject.getWindowIdForSelector(selector0));
        assertEquals(1, mSubject.getWindowIdForSelector(selector1));

        destroyActivity(activityController1);
    }

    @Test
    @Config(sdk = BaseRobolectricTestRunner.MIN_SDK)
    public void testAssertIndicesMismatch() {
        ActivityController<Activity> activityController0 = createActivity();
        Activity activity0 = activityController0.get();
        mSubject.requestSelector(
                activity0,
                mModalDialogManager,
                mProfileProviderSupplier,
                mTabCreatorManager,
                mNextTabPolicySupplier,
                mMismatchedIndicesHandler0,
                0,
                SupportedProfileType.MIXED);

        ActivityController<Activity> activityController1 = createActivity();
        Activity activity1 = activityController1.get();
        try (var ignored =
                HistogramWatcher.newSingleRecordWatcher(
                        TabWindowManager.ASSERT_INDICES_MATCH_HISTOGRAM_NAME
                                + TabWindowManager
                                        .ASSERT_INDICES_MATCH_HISTOGRAM_SUFFIX_NOT_REASSIGNED)) {
            mSubject.requestSelector(
                    activity1,
                    mModalDialogManager,
                    mProfileProviderSupplier,
                    mTabCreatorManager,
                    mNextTabPolicySupplier,
                    mMismatchedIndicesHandler1,
                    0,
                    SupportedProfileType.MIXED);
        } finally {
            destroyActivity(activityController1);
        }

        destroyActivity(activityController0);
    }

    @Test
    @Config(sdk = BaseRobolectricTestRunner.MIN_SDK)
    public void testWindowIdReassignmentWhenIndicesMismatch() {
        // Simulate successful window id mismatch handling, that will trigger reassignment.
        when(mMismatchedIndicesHandler1.handleMismatchedIndices(any(), anyBoolean(), anyBoolean()))
                .thenReturn(true);

        // Create activity0 and request its tab model selector to use window id 0.
        ActivityController<Activity> activityController0 = createActivity();
        Activity activity0 = activityController0.get();
        mSubject.requestSelector(
                activity0,
                mModalDialogManager,
                mProfileProviderSupplier,
                mTabCreatorManager,
                mNextTabPolicySupplier,
                mMismatchedIndicesHandler0,
                0,
                SupportedProfileType.MIXED);

        // Create activity1 and request its tab model selector to use window id 0.
        ActivityController<Activity> activityController1 = createActivity();
        Activity activity1 = activityController1.get();

        try (var ignored =
                HistogramWatcher.newSingleRecordWatcher(
                        TabWindowManager.ASSERT_INDICES_MATCH_HISTOGRAM_NAME
                                + TabWindowManager
                                        .ASSERT_INDICES_MATCH_HISTOGRAM_SUFFIX_REASSIGNED)) {
            var assignment =
                    mSubject.requestSelector(
                            activity1,
                            mModalDialogManager,
                            mProfileProviderSupplier,
                            mTabCreatorManager,
                            mNextTabPolicySupplier,
                            mMismatchedIndicesHandler1,
                            0,
                            SupportedProfileType.MIXED);
            assertEquals(
                    "Requested selector's window id assignment is incorrect.",
                    0,
                    (int) assignment.first);
        }

        // activity0's window id 0 assignment should be cleared and activity1 should be able to use
        // the
        // requested window id 0.
        assertEquals(
                "Window Id for activity0 should be cleared.",
                INVALID_WINDOW_ID,
                mSubject.getIdForWindow(activity0));
        assertEquals(
                "Requested window id for activity1 should be used.",
                0,
                mSubject.getIdForWindow(activity1));

        destroyActivity(activityController0);
        destroyActivity(activityController1);
    }

    @Test
    @Config(sdk = BaseRobolectricTestRunner.MIN_SDK)
    public void testWindowIdReassignmentSkipped() {
        // Simulate need for skipping reassignment.
        when(mMismatchedIndicesHandler1.skipIndexReassignment()).thenReturn(true);

        // Create activity0 and request its tab model selector to use window id 0.
        ActivityController<Activity> activityController0 = createActivity();
        Activity activity0 = activityController0.get();
        mSubject.requestSelector(
                activity0,
                mModalDialogManager,
                mProfileProviderSupplier,
                mTabCreatorManager,
                mNextTabPolicySupplier,
                mMismatchedIndicesHandler0,
                0,
                SupportedProfileType.MIXED);

        // Create activity1 and request its tab model selector to use window id 0, but it should be
        // assigned 1 instead, since reassignment on conflict should be ignored.
        ActivityController<Activity> activityController1 = createActivity();
        Activity activity1 = activityController1.get();
        var assignment =
                mSubject.requestSelector(
                        activity1,
                        mModalDialogManager,
                        mProfileProviderSupplier,
                        mTabCreatorManager,
                        mNextTabPolicySupplier,
                        mMismatchedIndicesHandler1,
                        0,
                        SupportedProfileType.MIXED);
        assertEquals(
                "Requested selector's window id assignment is incorrect.",
                1,
                (int) assignment.first);
        verify(mMismatchedIndicesHandler1, never())
                .handleMismatchedIndices(any(), anyBoolean(), anyBoolean());

        destroyActivity(activityController0);
        destroyActivity(activityController1);
    }

    @Test
    public void testCanTabStateBeDeleted() {
        ActivityController<Activity> activityController0 = createActivity();
        Activity activity0 = activityController0.get();
        Pair<@WindowId Integer, TabModelSelector> assignment0 =
                mSubject.requestSelector(
                        activity0,
                        mModalDialogManager,
                        mProfileProviderSupplier,
                        mTabCreatorManager,
                        mNextTabPolicySupplier,
                        mMismatchedIndicesHandler0,
                        0,
                        SupportedProfileType.MIXED);

        assertEquals(0, assignment0.first.intValue());
        MockTabModelSelector selector0 = (MockTabModelSelector) assignment0.second;
        selector0.markTabStateInitialized();

        var histogramWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Tabs.TabStateCleanupAbortedByArchive2", true);
        // First check if a non-existent tab can be deleted when the archived tab model is
        // null.
        assertFalse(mSubject.canTabStateBeDeleted(0, /* isIncognito= */ false));
        histogramWatcher.assertExpected();

        // Next set the archived tab model, but simulate like it hasn't finished loading.
        histogramWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Tabs.TabStateCleanupAbortedByArchive2", true);
        mSubject.setArchivedTabModelSelector(mArchivedTabModelSelector);
        doReturn(false).when(mArchivedTabModelSelector).isTabStateInitialized();
        assertFalse(mSubject.canTabStateBeDeleted(0, /* isIncognito= */ false));
        histogramWatcher.assertExpected();

        // Next simulate the archived tab model being loaded. This should call through to
        // #getTabById, but there is no tab.
        histogramWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Tabs.TabStateCleanupAbortedByArchive2", false);
        doReturn(true).when(mArchivedTabModelSelector).isTabStateInitialized();
        assertTrue(mSubject.canTabStateBeDeleted(0, /* isIncognito= */ false));
        histogramWatcher.assertExpected();

        // Now a tab exists, so it shouldn't be deletable.
        histogramWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Tabs.TabStateCleanupAbortedByArchive2", false);
        Tab tab1 = selector0.addMockTab();
        assertFalse(mSubject.canTabStateBeDeleted(tab1.getId(), /* isIncognito= */ false));
        histogramWatcher.assertExpected();

        // Simulate moving it to the archived model.
        histogramWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Tabs.TabStateCleanupAbortedByArchive2", false);
        doReturn(tab1).when(mArchivedTabModelSelector).getTabById(tab1.getId());
        selector0.closeTab(
                TabClosureParams.closeTab(tab1).allowUndo(/* allowUndo= */ false).build());
        assertFalse(mSubject.canTabStateBeDeleted(tab1.getId(), /* isIncognito= */ false));
        histogramWatcher.assertExpected();

        // Tabs in other profiles (incognito or a distinct regular profile) must also prevent
        // deletion.
        Tab incognitoTab = selector0.addMockIncognitoTab();
        assertFalse(mSubject.canTabStateBeDeleted(incognitoTab.getId(), /* isIncognito= */ true));

        final @TabId int otherProfileTabId = 456;
        mAsyncTabParamsManager.add(
                otherProfileTabId,
                new TabReparentingParams(
                        new MockTab(otherProfileTabId, mOtherProfile),
                        /* sourceSelector= */ null,
                        /* shouldReload= */ false,
                        /* finalizeCallback= */ null,
                        /* recreationToken= */ AsyncTabParams.NO_RECREATION_TOKEN));
        assertFalse(mSubject.canTabStateBeDeleted(otherProfileTabId, /* isIncognito= */ false));

        destroyActivity(activityController0);
    }

    @Test
    public void testCanTabThumbnailBeDeleted() {
        ActivityController<Activity> activityController0 = createActivity();
        Activity activity0 = activityController0.get();
        Pair<@WindowId Integer, TabModelSelector> assignment0 =
                mSubject.requestSelector(
                        activity0,
                        mModalDialogManager,
                        mProfileProviderSupplier,
                        mTabCreatorManager,
                        mNextTabPolicySupplier,
                        mMismatchedIndicesHandler0,
                        0,
                        SupportedProfileType.MIXED);

        assertEquals(0, assignment0.first.intValue());
        MockTabModelSelector selector0 = (MockTabModelSelector) assignment0.second;
        selector0.markTabStateInitialized();

        var histogramWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Tabs.TabThumbnailCleanupAbortedByArchive2", true);
        // First check if a non-existent tab can be deleted when the archived tab model is
        // null.
        assertFalse(mSubject.canTabThumbnailBeDeleted(0));
        histogramWatcher.assertExpected();

        // Next set the archived tab model, but simulate like it hasn't finished loading.
        histogramWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Tabs.TabThumbnailCleanupAbortedByArchive2", true);
        mSubject.setArchivedTabModelSelector(mArchivedTabModelSelector);
        doReturn(false).when(mArchivedTabModelSelector).isTabStateInitialized();
        assertFalse(mSubject.canTabThumbnailBeDeleted(0));
        histogramWatcher.assertExpected();

        // Next simulate the archived tab model being loaded. This should call through to
        // #getTabById, but there is no tab.
        histogramWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Tabs.TabThumbnailCleanupAbortedByArchive2", false);
        doReturn(true).when(mArchivedTabModelSelector).isTabStateInitialized();
        assertTrue(mSubject.canTabThumbnailBeDeleted(0));
        histogramWatcher.assertExpected();

        // Now a tab exists, so it shouldn't be deletable.
        histogramWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Tabs.TabThumbnailCleanupAbortedByArchive2", false);
        Tab tab1 = selector0.addMockTab();
        assertFalse(mSubject.canTabThumbnailBeDeleted(tab1.getId()));
        histogramWatcher.assertExpected();

        // Simulate moving it to the archived model.
        histogramWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Tabs.TabThumbnailCleanupAbortedByArchive2", false);
        doReturn(tab1).when(mArchivedTabModelSelector).getTabById(tab1.getId());
        selector0.closeTab(
                TabClosureParams.closeTab(tab1).allowUndo(/* allowUndo= */ false).build());
        assertFalse(mSubject.canTabThumbnailBeDeleted(tab1.getId()));
        histogramWatcher.assertExpected();

        // Tabs in other profiles (incognito or a distinct regular profile) must also prevent
        // deletion.
        Tab incognitoTab = selector0.addMockIncognitoTab();
        assertFalse(mSubject.canTabThumbnailBeDeleted(incognitoTab.getId()));

        final @TabId int otherProfileTabId = 456;
        mAsyncTabParamsManager.add(
                otherProfileTabId,
                new TabReparentingParams(
                        new MockTab(otherProfileTabId, mOtherProfile),
                        /* sourceSelector= */ null,
                        /* shouldReload= */ false,
                        /* finalizeCallback= */ null,
                        /* recreationToken= */ AsyncTabParams.NO_RECREATION_TOKEN));
        assertFalse(mSubject.canTabThumbnailBeDeleted(otherProfileTabId));

        destroyActivity(activityController0);
    }

    @Test
    public void testRequestSelectorWithoutActivity() {
        // Request calls for the same window id should reuse the same selector.
        TabModelSelector selector1 = mSubject.requestSelectorWithoutActivity(0, mProfile);
        TabModelSelector selector2 = mSubject.requestSelectorWithoutActivity(0, mProfile);
        assertEquals(selector1, selector2);

        // Shutting down the selector will cause the next request to generate a new selector.
        mSubject.shutdownIfHeadless(0);
        TabModelSelector selector3 = mSubject.requestSelectorWithoutActivity(0, mProfile);
        assertNotEquals(selector1, selector3);

        // Making an activity will shutdown the old headless selector and make a tabbed selector.
        ActivityController<Activity> activityController = createActivity();
        Activity activity = activityController.get();
        Pair<@WindowId Integer, TabModelSelector> assignment0 =
                mSubject.requestSelector(
                        activity,
                        mModalDialogManager,
                        mProfileProviderSupplier,
                        mTabCreatorManager,
                        mNextTabPolicySupplier,
                        mMismatchedIndicesHandler0,
                        0,
                        SupportedProfileType.MIXED);
        TabModelSelector selector4 = assignment0.second;
        assertNotEquals(selector3, selector4);

        // This selector should reuse the tabbed selector created by the activity.
        TabModelSelector selector5 = mSubject.requestSelectorWithoutActivity(0, mProfile);
        assertEquals(selector4, selector5);

        // Shutdown should now no-op because the backing selector is tabbed.
        mSubject.shutdownIfHeadless(0);
        TabModelSelector selector6 = mSubject.requestSelectorWithoutActivity(0, mProfile);
        assertEquals(selector5, selector6);

        // Destroying the activity should result in a new (headless) selector when requested.
        destroyActivity(activityController);
        TabModelSelector selector7 = mSubject.requestSelectorWithoutActivity(0, mProfile);
        assertNotEquals(selector6, selector7);

        // Different window ids gets different selectors.
        TabModelSelector selector8 = mSubject.requestSelectorWithoutActivity(1, mProfile);
        assertNotEquals(selector7, selector8);
    }

    @Test
    public void testRequestSelectorWithoutActivity_normalizesOffTheRecordProfile() {
        TestProfile regular = TestProfile.createRegular("Profile 1");
        TestProfile incognito = TestProfile.createIncognito(regular);
        MockTabModelSelector headless =
                new MockTabModelSelector(regular, incognito, 0, 0, null, TabModelType.HEADLESS);
        when(mTabModelSelectorFactory.buildHeadlessSelector(eq(1), eq(regular)))
                .thenReturn(Pair.create(headless, mDestroyable));

        TabWindowManagerImpl tabWindowManager = createTabWindowManager(mTabModelSelectorFactory);
        assertEquals(headless, tabWindowManager.requestSelectorWithoutActivity(1, incognito));
        verify(mTabModelSelectorFactory).buildHeadlessSelector(1, regular);
        verify(mTabModelSelectorFactory, never()).buildHeadlessSelector(1, incognito);
    }

    @Test
    public void testKeepAllTabModelsLoaded() {
        Set<Integer> windowIds = Set.of(0, 1, 2);

        ActivityController<Activity> activityController0 = createActivity();
        Activity activity0 = activityController0.get();
        mSubject.requestSelector(
                activity0,
                mModalDialogManager,
                mProfileProviderSupplier,
                mTabCreatorManager,
                mNextTabPolicySupplier,
                mMismatchedIndicesHandler0,
                0,
                SupportedProfileType.MIXED);

        assertEquals(1, mSubject.getAllTabModelSelectors().size());

        mSubject.keepAllTabModelsLoaded(windowIds, mProfile);
        assertEquals(3, mSubject.getAllTabModelSelectors().size());

        ActivityController<Activity> activityController1 = createActivity();
        Activity activity1 = activityController1.get();
        mSubject.requestSelector(
                activity1,
                mModalDialogManager,
                mProfileProviderSupplier,
                mTabCreatorManager,
                mNextTabPolicySupplier,
                mMismatchedIndicesHandler0,
                1,
                SupportedProfileType.MIXED);

        mSubject.keepAllTabModelsLoaded(windowIds, mProfile);
        assertEquals(3, mSubject.getAllTabModelSelectors().size());

        destroyActivity(activityController1);
        assertEquals(3, mSubject.getAllTabModelSelectors().size());

        // Shutting down the last activity shouldn't trigger any headless init and should destroy
        // any existing headless selectors.
        destroyActivity(activityController0);
        assertEquals(0, mSubject.getAllTabModelSelectors().size());
    }

    @Test
    public void testDestroyLastActivityDestroysHeadlessSelectors() {
        when(mTabModelSelectorFactory.buildTabbedSelector(
                        any(), any(), any(), any(), any(), anyInt()))
                .thenAnswer(
                        _ ->
                                new MockTabModelSelector(
                                        mProfile,
                                        mIncognitoProfile,
                                        /* tabCount= */ 0,
                                        /* incognitoTabCount= */ 0,
                                        /* delegate= */ null));
        when(mTabModelSelectorFactory.buildHeadlessSelector(anyInt(), any()))
                .thenReturn(new Pair<>(mTabModelSelector, mDestroyable));
        TabWindowManagerImpl tabWindowManager = createTabWindowManager(mTabModelSelectorFactory);

        ActivityController<Activity> activityController0 = createActivity();
        Activity activity0 = activityController0.get();
        tabWindowManager.requestSelector(
                activity0,
                mModalDialogManager,
                mProfileProviderSupplier,
                mTabCreatorManager,
                mNextTabPolicySupplier,
                mMismatchedIndicesHandler0,
                0,
                SupportedProfileType.MIXED);

        ActivityController<Activity> activityController1 = createActivity();
        Activity activity1 = activityController1.get();
        tabWindowManager.requestSelector(
                activity1,
                mModalDialogManager,
                mProfileProviderSupplier,
                mTabCreatorManager,
                mNextTabPolicySupplier,
                mMismatchedIndicesHandler1,
                1,
                SupportedProfileType.MIXED);

        tabWindowManager.keepAllTabModelsLoaded(Set.of(0, 1), mProfile);
        assertEquals(2, tabWindowManager.getAllTabModelSelectors().size());

        // Destroying Window 1 while Window 0 is still active spawns a headless selector for
        // Window 1.
        destroyActivity(activityController1);
        assertEquals(2, tabWindowManager.getAllTabModelSelectors().size());
        verify(mDestroyable, never()).destroy();

        // Destroying Window 0 (the last activity) should destroy Window 1's headless selector.
        destroyActivity(activityController0);
        assertEquals(0, tabWindowManager.getAllTabModelSelectors().size());
        verify(mDestroyable).destroy();
        tabWindowManager.destroy();
    }

    @Test
    public void testKeepAllTabModelsLoaded_broadcast() {
        TabGroupSyncServiceFactory.setForTesting(mTabGroupSyncService);

        // The default mock TabModelSelectorFactory is hard to verify
        // broadcastSessionRestoreComplete with. So this test creates just enough to verify it
        // grabs a random selector and broadcasts.
        when(mTabModelSelectorFactory.buildHeadlessSelector(anyInt(), any()))
                .thenReturn(new Pair<>(mTabModelSelector, mDestroyable));
        when(mTabModelSelector.isTabStateInitialized()).thenReturn(true);
        when(mTabModelSelector.getModel(anyBoolean())).thenReturn(mTabModel);
        when(mTabModelSelector.getProfile(false)).thenReturn(mProfile);
        when(mTabModel.containsTabGroup(GROUP_ID)).thenReturn(true);
        when(mTabGroupSyncService.getAllGroupIds()).thenReturn(new String[] {});
        TabWindowManagerImpl tabWindowManager = createTabWindowManager(mTabModelSelectorFactory);

        tabWindowManager.keepAllTabModelsLoaded(Set.of(0), mProfile);
        RobolectricUtil.runAllBackgroundAndUi();
        verify(mTabModel).broadcastSessionRestoreComplete();
        tabWindowManager.destroy();
    }

    @Test
    public void testKeepAllTabModelsLoaded_fallback() {
        TabGroupSyncServiceFactory.setForTesting(mTabGroupSyncService);
        when(mTabModelSelectorFactory.buildTabbedSelector(
                        any(), any(), any(), any(), any(), anyInt()))
                .thenReturn(mTabModelSelector);
        when(mTabModelSelector.isTabStateInitialized()).thenReturn(true);
        when(mTabModelSelector.getModel(anyBoolean())).thenReturn(mTabModel);
        when(mTabModelSelector.getProfile(false)).thenReturn(mProfile);
        when(mTabGroupSyncService.getAllGroupIds()).thenReturn(new String[] {});
        TabWindowManagerImpl tabWindowManager = createTabWindowManager(mTabModelSelectorFactory);

        ActivityController<Activity> activityController0 = createActivity();
        Activity activity0 = activityController0.get();
        tabWindowManager.requestSelector(
                activity0,
                mModalDialogManager,
                mProfileProviderSupplier,
                mTabCreatorManager,
                mNextTabPolicySupplier,
                mMismatchedIndicesHandler0,
                0,
                SupportedProfileType.MIXED);
        assertEquals(1, tabWindowManager.getAllTabModelSelectors().size());

        // A pre-31 device would not use persisted window ids.
        tabWindowManager.keepAllTabModelsLoaded(Collections.emptySet(), mProfile);
        assertEquals(1, tabWindowManager.getAllTabModelSelectors().size());
        RobolectricUtil.runAllBackgroundAndUi();
        verify(mTabModel).broadcastSessionRestoreComplete();

        destroyActivity(activityController0);
        tabWindowManager.destroy();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CROSS_WINDOW_TAB_GROUP_OPERATIONS)
    public void testForProfile_findWindowIdForTabGroup() {
        TestProfile profileA = TestProfile.createRegular("Profile 1");
        TestProfile profileB = TestProfile.createRegular("Profile 2");
        TestProfile otrProfileA = TestProfile.createIncognito(profileA);
        TestProfile otrProfileB = TestProfile.createIncognito(profileB);
        TabGroupId groupA = TabGroupId.generateNew();
        TabGroupId groupB = TabGroupId.generateNew();
        TabGroupId groupOtrA = TabGroupId.generateNew();
        TabGroupId closingGroupB = TabGroupId.generateNew();
        TabGroupId uninitGroupA = TabGroupId.generateNew();

        TabModelSelector selectorA =
                createInitializedSelector(
                        createModelWithGroup(profileA, groupA, null),
                        createModelWithGroup(otrProfileA, groupOtrA, null));
        TabModelSelector selectorB =
                createInitializedSelector(
                        createModelWithGroup(profileB, groupB, closingGroupB),
                        new StubTabModel(true, otrProfileB));
        TabModelSelector uninitSelectorA =
                createSelectorWithModels(
                        createModelWithGroup(profileA, uninitGroupA, uninitGroupA),
                        EmptyTabModel.getInstance(true));

        when(mTabModelSelectorFactory.buildHeadlessSelector(eq(1), any()))
                .thenReturn(Pair.create(selectorA, mDestroyable));
        when(mTabModelSelectorFactory.buildHeadlessSelector(eq(2), any()))
                .thenReturn(Pair.create(selectorB, mDestroyable));
        when(mTabModelSelectorFactory.buildHeadlessSelector(eq(3), any()))
                .thenReturn(Pair.create(uninitSelectorA, mDestroyable));

        TabWindowManagerImpl tabWindowManager = createTabWindowManager(mTabModelSelectorFactory);
        tabWindowManager.requestSelectorWithoutActivity(1, profileA);
        tabWindowManager.requestSelectorWithoutActivity(2, profileB);
        tabWindowManager.requestSelectorWithoutActivity(3, profileA);

        ProfileTabWindowLookup lookupA = tabWindowManager.forProfile(profileA);
        ProfileTabWindowLookup lookupB = tabWindowManager.forProfile(profileB);
        ProfileTabWindowLookup lookupOtrA = tabWindowManager.forProfile(otrProfileA);
        ProfileTabWindowLookup lookupOtrB = tabWindowManager.forProfile(otrProfileB);

        assertEquals(1, lookupA.findWindowIdForTabGroup(groupA));
        assertEquals(INVALID_WINDOW_ID, lookupB.findWindowIdForTabGroup(groupA));
        assertEquals(INVALID_WINDOW_ID, lookupOtrA.findWindowIdForTabGroup(groupA));

        assertEquals(2, lookupB.findWindowIdForTabGroup(groupB));
        assertEquals(INVALID_WINDOW_ID, lookupA.findWindowIdForTabGroup(groupB));

        assertEquals(1, lookupOtrA.findWindowIdForTabGroup(groupOtrA));
        assertEquals(INVALID_WINDOW_ID, lookupA.findWindowIdForTabGroup(groupOtrA));
        assertEquals(INVALID_WINDOW_ID, lookupOtrB.findWindowIdForTabGroup(groupOtrA));

        assertEquals(INVALID_WINDOW_ID, lookupB.findWindowIdForTabGroup(closingGroupB));
        assertEquals(INVALID_WINDOW_ID, lookupB.findWindowIdForTabGroup(closingGroupB, false));
        assertEquals(2, lookupB.findWindowIdForTabGroup(closingGroupB, true));
        assertEquals(INVALID_WINDOW_ID, lookupA.findWindowIdForTabGroup(closingGroupB, true));

        assertEquals(INVALID_WINDOW_ID, lookupA.findWindowIdForTabGroup(uninitGroupA));
        assertEquals(INVALID_WINDOW_ID, lookupA.findWindowIdForTabGroup(uninitGroupA, true));
    }

    @Test
    @DisableFeatures(ChromeFeatureList.CROSS_WINDOW_TAB_GROUP_OPERATIONS)
    public void testForProfile_findWindowIdForTabGroup_incognito_flagDisabled() {
        TabModelSelector selector =
                createInitializedSelector(
                        new StubTabModel(false, mProfile),
                        createModelWithGroup(mIncognitoProfile, GROUP_ID, null));
        when(mTabModelSelectorFactory.buildHeadlessSelector(anyInt(), any()))
                .thenReturn(new Pair<>(selector, mDestroyable));

        TabWindowManagerImpl tabWindowManager = createTabWindowManager(mTabModelSelectorFactory);
        tabWindowManager.requestSelectorWithoutActivity(1, mProfile);
        assertEquals(
                INVALID_WINDOW_ID,
                tabWindowManager.forProfile(mIncognitoProfile).findWindowIdForTabGroup(GROUP_ID));
    }

    @Test
    public void testGetTabWindowInfoById() {
        ActivityController<Activity> activityController0 = createActivity();
        Activity activity0 = activityController0.get();
        ActivityController<Activity> activityController1 = createActivity();
        Activity activity1 = activityController1.get();
        @WindowId int window0 = 0;
        @WindowId int window1 = 1;
        Pair<@WindowId Integer, TabModelSelector> assignment0 =
                mSubject.requestSelector(
                        activity0,
                        mModalDialogManager,
                        mProfileProviderSupplier,
                        mTabCreatorManager,
                        mNextTabPolicySupplier,
                        mMismatchedIndicesHandler0,
                        window0,
                        SupportedProfileType.MIXED);
        Pair<@WindowId Integer, TabModelSelector> assignment1 =
                mSubject.requestSelector(
                        activity1,
                        mModalDialogManager,
                        mProfileProviderSupplier,
                        mTabCreatorManager,
                        mNextTabPolicySupplier,
                        mMismatchedIndicesHandler1,
                        window1,
                        SupportedProfileType.MIXED);
        MockTabModelSelector selector0 = (MockTabModelSelector) assignment0.second;
        MockTabModelSelector selector1 = (MockTabModelSelector) assignment1.second;
        Tab tab1 = selector0.addMockTab();
        Tab tab2 = selector1.addMockIncognitoTab();

        TabWindowInfo info = mSubject.getTabWindowInfoById(tab1.getId() - 1);
        assertNull(info);

        info = mSubject.getTabWindowInfoById(tab1.getId());
        assertNotNull(info);
        assertEquals(tab1, info.tab);
        assertEquals(selector0, info.tabModelSelector);
        assertEquals(window0, info.windowId);
        assertEquals(TabWindowInfo.TabWindowType.TABBED, info.type);

        info = mSubject.getTabWindowInfoById(tab2.getId());
        assertNotNull(info);
        assertEquals(tab2, info.tab);
        assertEquals(selector1, info.tabModelSelector);
        assertEquals(window1, info.windowId);
        assertEquals(TabWindowInfo.TabWindowType.TABBED, info.type);

        // Test headless tabs.
        TabModelSelector headlessSelector = mSubject.requestSelectorWithoutActivity(2, mProfile);
        MockTabModel headlessModel = (MockTabModel) headlessSelector.getModel(false);
        Tab headlessTab = headlessModel.addTab(99);
        info = mSubject.getTabWindowInfoById(headlessTab.getId());
        assertNotNull(info);
        assertEquals(headlessTab, info.tab);
        assertEquals(headlessSelector, info.tabModelSelector);
        assertEquals(2, info.windowId);
        assertEquals(TabWindowInfo.TabWindowType.HEADLESS, info.type);

        info = mSubject.getTabWindowInfoById(tab2.getId() + 1);
        assertNull(info);
    }

    @Test
    public void testIsAllTabStateInitialized() {
        ActivityController<Activity> activityController0 = createActivity();
        Activity activity0 = activityController0.get();
        Pair<@WindowId Integer, TabModelSelector> assignment0 =
                mSubject.requestSelector(
                        activity0,
                        mModalDialogManager,
                        mProfileProviderSupplier,
                        mTabCreatorManager,
                        mNextTabPolicySupplier,
                        mMismatchedIndicesHandler0,
                        0,
                        SupportedProfileType.MIXED);

        MockTabModelSelector selector0 = (MockTabModelSelector) assignment0.second;

        TabWindowManager.Observer observer = mock(TabWindowManager.Observer.class);
        mSubject.addObserver(observer);

        assertFalse(mSubject.isAllTabStateInitialized());
        verify(observer, never()).onAllTabModelStateInitialized();

        mSubject.keepAllTabModelsLoaded(Set.of(0), mProfile);
        selector0.markTabStateInitialized();

        doReturn(true).when(mArchivedTabModelSelector).isTabStateInitialized();
        mSubject.setArchivedTabModelSelector(mArchivedTabModelSelector);
        assertTrue(mSubject.isAllTabStateInitialized());
        verify(observer).onAllTabModelStateInitialized();

        destroyActivity(activityController0);
    }

    @Test
    public void testIsAllTabStateInitialized_ArchivedLoadsFirst() {
        ActivityController<Activity> activityController0 = createActivity();
        Activity activity0 = activityController0.get();
        Pair<@WindowId Integer, TabModelSelector> assignment0 =
                mSubject.requestSelector(
                        activity0,
                        mModalDialogManager,
                        mProfileProviderSupplier,
                        mTabCreatorManager,
                        mNextTabPolicySupplier,
                        mMismatchedIndicesHandler0,
                        0,
                        SupportedProfileType.MIXED);

        MockTabModelSelector selector0 = (MockTabModelSelector) assignment0.second;

        ActivityController<Activity> activityController1 = createActivity();
        Activity activity1 = activityController1.get();
        Pair<@WindowId Integer, TabModelSelector> assignment1 =
                mSubject.requestSelector(
                        activity1,
                        mModalDialogManager,
                        mProfileProviderSupplier,
                        mTabCreatorManager,
                        mNextTabPolicySupplier,
                        mMismatchedIndicesHandler1,
                        1,
                        SupportedProfileType.MIXED);

        MockTabModelSelector selector1 = (MockTabModelSelector) assignment1.second;

        TabWindowManager.Observer observer = mock();
        mSubject.addObserver(observer);

        // Simulate initialization flow.
        MockTabModelSelector archivedSelector =
                new MockTabModelSelector(mProfile, mIncognitoProfile, 0, 0, null);
        mSubject.setArchivedTabModelSelector(archivedSelector);

        // The Archived model initialization hasn't finished yet.
        assertFalse(mSubject.isAllTabStateInitialized());
        verify(observer, never()).onAllTabModelStateInitialized();

        mSubject.keepAllTabModelsLoaded(Set.of(0, 1), mProfile);

        // Simulate initialization completion
        selector0.markTabStateInitialized();
        selector1.markTabStateInitialized();
        archivedSelector.markTabStateInitialized();

        assertTrue(mSubject.isAllTabStateInitialized());
        verify(observer, times(1)).onAllTabModelStateInitialized();

        destroyActivity(activityController0);
        destroyActivity(activityController1);
    }

    @Test
    public void testReassignWindowIdDoesNotLeakHeadlessSelector() {
        ActivityController<Activity> activityController0 = createActivity();
        Activity activity0 = activityController0.get();
        ActivityController<Activity> activityController1 = createActivity();
        Activity activity1 = activityController1.get();
        ActivityController<Activity> activityController1Replacement = createActivity();
        Activity activity1Replacement = activityController1Replacement.get();

        when(mTabModelSelectorFactory.buildTabbedSelector(
                        any(), any(), any(), any(), any(), anyInt()))
                .thenAnswer(
                        _ ->
                                new MockTabModelSelector(
                                        mProfile,
                                        mIncognitoProfile,
                                        /* tabCount= */ 0,
                                        /* incognitoTabCount= */ 0,
                                        /* delegate= */ null));
        when(mTabModelSelectorFactory.buildHeadlessSelector(anyInt(), any()))
                .thenReturn(new Pair<>(mTabModelSelector, mDestroyable));

        TabWindowManagerImpl tabWindowManager = createTabWindowManager(mTabModelSelectorFactory);
        tabWindowManager.requestSelector(
                activity0,
                mModalDialogManager,
                mProfileProviderSupplier,
                mTabCreatorManager,
                mNextTabPolicySupplier,
                mMismatchedIndicesHandler0,
                0,
                SupportedProfileType.MIXED);
        tabWindowManager.requestSelector(
                activity1,
                mModalDialogManager,
                mProfileProviderSupplier,
                mTabCreatorManager,
                mNextTabPolicySupplier,
                mMismatchedIndicesHandler1,
                1,
                SupportedProfileType.MIXED);

        tabWindowManager.keepAllTabModelsLoaded(Set.of(0, 1), mProfile);

        // Request window ID 1 for a replacement activity while activity1 is still assigned to 1,
        // triggering assertIndicesMatch() -> reassignWindowId().
        MismatchedIndicesHandler reassignHandler = mock();
        when(reassignHandler.handleMismatchedIndices(eq(activity1), anyBoolean(), anyBoolean()))
                .thenReturn(true);
        Pair<Integer, TabModelSelector> replacementAssignment =
                tabWindowManager.requestSelector(
                        activity1Replacement,
                        mModalDialogManager,
                        mProfileProviderSupplier,
                        mTabCreatorManager,
                        mNextTabPolicySupplier,
                        reassignHandler,
                        1,
                        SupportedProfileType.MIXED);
        assertEquals(Integer.valueOf(1), replacementAssignment.first);
        assertEquals(2, tabWindowManager.getAllTabModelSelectors().size());

        // Reassigning window ID 1 must not spawn a headless selector for window ID 1.
        verify(mTabModelSelectorFactory, never()).buildHeadlessSelector(eq(1), any());

        destroyActivity(activityController1);
        destroyActivity(activityController1Replacement);
        destroyActivity(activityController0);

        assertEquals(0, tabWindowManager.getAllTabModelSelectors().size());
        tabWindowManager.destroy();
    }

    @Test
    public void testDestroy() {
        ActivityController<Activity> activityController0 = createActivity();
        Activity activity0 = activityController0.get();

        Pair<Integer, TabModelSelector> assignment0 =
                mSubject.requestSelector(
                        activity0,
                        mModalDialogManager,
                        mProfileProviderSupplier,
                        mTabCreatorManager,
                        mNextTabPolicySupplier,
                        mMismatchedIndicesHandler0,
                        0,
                        SupportedProfileType.MIXED);

        MockTabModelSelector selector0 = (MockTabModelSelector) assignment0.second;
        MockTabModelSelector archivedSelector =
                new MockTabModelSelector(
                        mProfile,
                        mIncognitoProfile,
                        /* tabCount= */ 0,
                        /* incognitoTabCount= */ 0,
                        /* delegate= */ null);
        mSubject.setArchivedTabModelSelector(archivedSelector);
        mSubject.keepAllTabModelsLoaded(Set.of(0, 1), mProfile);

        selector0.markTabStateInitialized();
        ((MockTabModelSelector) mSubject.getTabModelSelectorById(1)).markTabStateInitialized();
        assertFalse(mSubject.isAllTabStateInitialized());
        archivedSelector.markTabStateInitialized();
        assertTrue(mSubject.isAllTabStateInitialized());
        assertEquals(2, mSubject.getAllTabModelSelectors().size());

        mSubject.destroy();

        assertFalse(mSubject.isAllTabStateInitialized());
        assertNull(mSubject.getArchivedTabModelSelector());
        assertEquals(0, mSubject.getAllTabModelSelectors().size());

        destroyActivity(activityController0);
    }

    @Test
    public void testWarmRelaunchResetsLoadedTabModelsState() {
        ActivityController<Activity> activityController0 = createActivity();
        Activity activity0 = activityController0.get();

        Pair<Integer, TabModelSelector> assignment0 =
                mSubject.requestSelector(
                        activity0,
                        mModalDialogManager,
                        mProfileProviderSupplier,
                        mTabCreatorManager,
                        mNextTabPolicySupplier,
                        mMismatchedIndicesHandler0,
                        0,
                        SupportedProfileType.MIXED);
        MockTabModelSelector selector0 = (MockTabModelSelector) assignment0.second;
        MockTabModelSelector archivedSelector =
                new MockTabModelSelector(
                        mProfile,
                        mIncognitoProfile,
                        /* tabCount= */ 0,
                        /* incognitoTabCount= */ 0,
                        /* delegate= */ null);
        mSubject.setArchivedTabModelSelector(archivedSelector);
        mSubject.keepAllTabModelsLoaded(Set.of(0, 1), mProfile);
        selector0.markTabStateInitialized();
        ((MockTabModelSelector) mSubject.getTabModelSelectorById(1)).markTabStateInitialized();
        assertFalse(mSubject.isAllTabStateInitialized());
        archivedSelector.markTabStateInitialized();
        assertTrue(mSubject.isAllTabStateInitialized());

        // Destroying all activities resets loaded tab models state so warm relaunches
        // cleanly re-initialize instead of triggering premature persistent store cleanup.
        destroyActivity(activityController0);
        assertFalse(mSubject.isAllTabStateInitialized());
        assertNull(mSubject.getArchivedTabModelSelector());
        assertEquals(0, mSubject.getAllTabModelSelectors().size());

        // Warm relaunch: new activity + keepAllTabModelsLoaded + setArchivedTabModelSelector.
        ActivityController<Activity> activityControllerRelaunch = createActivity();
        Activity activityRelaunch = activityControllerRelaunch.get();
        Pair<Integer, TabModelSelector> relaunchAssignment =
                mSubject.requestSelector(
                        activityRelaunch,
                        mModalDialogManager,
                        mProfileProviderSupplier,
                        mTabCreatorManager,
                        mNextTabPolicySupplier,
                        mMismatchedIndicesHandler0,
                        0,
                        SupportedProfileType.MIXED);
        MockTabModelSelector relaunchSelector = (MockTabModelSelector) relaunchAssignment.second;
        MockTabModelSelector relaunchArchivedSelector =
                new MockTabModelSelector(
                        mProfile,
                        mIncognitoProfile,
                        /* tabCount= */ 0,
                        /* incognitoTabCount= */ 0,
                        /* delegate= */ null);
        mSubject.setArchivedTabModelSelector(relaunchArchivedSelector);
        mSubject.keepAllTabModelsLoaded(Set.of(0, 1), mProfile);
        relaunchSelector.markTabStateInitialized();
        ((MockTabModelSelector) mSubject.getTabModelSelectorById(1)).markTabStateInitialized();
        assertFalse(mSubject.isAllTabStateInitialized());
        relaunchArchivedSelector.markTabStateInitialized();
        assertTrue(mSubject.isAllTabStateInitialized());

        destroyActivity(activityControllerRelaunch);
    }

    private MockTabModelSelector setupRecreateSubject() {
        TabGroupSyncServiceFactory.setForTesting(mTabGroupSyncService);
        when(mTabGroupSyncService.getAllGroupIds()).thenReturn(new String[0]);
        when(mTabModelSelectorFactory.buildTabbedSelector(
                        any(), any(), any(), any(), any(), anyInt()))
                .thenAnswer(
                        _ -> {
                            MockTabModelSelector selector =
                                    spy(
                                            new MockTabModelSelector(
                                                    mProfile, mIncognitoProfile, 0, 0, null));
                            doReturn(mTabModel).when(selector).getModel(false);
                            return selector;
                        });
        when(mTabModelSelectorFactory.buildHeadlessSelector(anyInt(), any()))
                .thenAnswer(
                        _ ->
                                Pair.create(
                                        new MockTabModelSelector(
                                                mProfile,
                                                mIncognitoProfile,
                                                0,
                                                0,
                                                null,
                                                TabModelType.HEADLESS),
                                        mDestroyable));
        mSubject.destroy();
        mSubject = createTabWindowManager(mTabModelSelectorFactory);
        MockTabModelSelector archivedSelector =
                new MockTabModelSelector(
                        mProfile, mIncognitoProfile, 0, 0, null, TabModelType.ARCHIVED);
        mSubject.setArchivedTabModelSelector(archivedSelector);
        archivedSelector.markTabStateInitialized();
        return archivedSelector;
    }

    @Test
    public void testActivityRecreate_PreservesHeadlessAndArchivedSelectorsAndGatesCleanup() {
        MockTabModelSelector archivedSelector = setupRecreateSubject();
        ActivityController<Activity> activityController0 = createActivity();
        MockTabModelSelector staleSelector0 = requestMockSelector(activityController0.get(), 0);
        mSubject.keepAllTabModelsLoaded(Set.of(0, 1), mProfile);

        ActivityController<Activity> activityController1 = createActivity();
        MockTabModelSelector activeSelector1 = requestMockSelector(activityController1.get(), 1);
        verify(mDestroyable).destroy();
        clearInvocations(mDestroyable);

        // Recreating slot 0 reserves it so colliding slot-1 requests pick slot 2 instead.
        activityController0.recreate();
        var collidingController = createActivity();
        var collidingAssignment =
                assertNonNull(
                        mSubject.requestSelector(
                                collidingController.get(),
                                mModalDialogManager,
                                mProfileProviderSupplier,
                                mTabCreatorManager,
                                mNextTabPolicySupplier,
                                mMismatchedIndicesHandler1,
                                1,
                                SupportedProfileType.MIXED));
        assertEquals(2, (int) collidingAssignment.first);
        destroyActivity(collidingController);
        assertTrue(mSubject.shutdownIfHeadless(2));
        clearInvocations(mDestroyable);
        ShadowLooper.runUiThreadTasks();

        MockTabModelSelector selector0 = requestMockSelector(activityController0.get(), 0);
        mSubject.keepAllTabModelsLoaded(Set.of(0, 1), mProfile);
        staleSelector0.markTabStateInitialized();
        activeSelector1.markTabStateInitialized();
        assertFalse(mSubject.isAllTabStateInitialized());
        selector0.markTabStateInitialized();
        ShadowLooper.runUiThreadTasks();
        assertTrue(mSubject.isAllTabStateInitialized());
        verify(mTabModel, times(1)).broadcastSessionRestoreComplete();

        destroyActivity(activityController1);
        TabModelSelector selector1 = mSubject.getTabModelSelectorById(1);
        assertNotNull(selector1);
        ((MockTabModelSelector) selector1).markTabStateInitialized();

        TabWindowManager.Observer observer = mock(TabWindowManager.Observer.class);
        mSubject.addObserver(observer);
        clearInvocations(observer);

        activityController0.recreate();
        ShadowLooper.runUiThreadTasks();
        assertFalse(mSubject.isAllTabStateInitialized());
        assertFalse(mSubject.canTabStateBeDeleted(999, /* isIncognito= */ false));
        assertFalse(mSubject.canTabThumbnailBeDeleted(999));
        MockTabModelSelector recreatedSelector = requestMockSelector(activityController0.get(), 0);
        assertFalse(mSubject.canTabStateBeDeleted(999, /* isIncognito= */ false));
        recreatedSelector.markTabStateInitialized();
        ShadowLooper.runUiThreadTasks();

        assertSame(selector1, mSubject.getTabModelSelectorById(1));
        assertSame(archivedSelector, mSubject.getArchivedTabModelSelector());
        assertTrue(mSubject.isAllTabStateInitialized());
        assertTrue(mSubject.canTabStateBeDeleted(999, /* isIncognito= */ false));
        assertTrue(mSubject.canTabThumbnailBeDeleted(999));
        verify(observer, never()).onTabStateInitialized();
        verify(observer).onAllTabModelStateInitialized();
        mSubject.keepAllTabModelsLoaded(Set.of(0, 1), mProfile);
        ShadowLooper.runUiThreadTasks();
        verify(mTabModel, times(1)).broadcastSessionRestoreComplete();

        destroyActivity(activityController0);
    }

    @Test
    public void testActivityRecreate_BeforeRestoreCompleteTaskRuns_DefersBroadcast() {
        setupRecreateSubject();
        ActivityController<Activity> activityController0 = createActivity();
        MockTabModelSelector selector0 = requestMockSelector(activityController0.get(), 0);
        mSubject.keepAllTabModelsLoaded(Set.of(0), mProfile);

        TabWindowManager.Observer observer = mock(TabWindowManager.Observer.class);
        mSubject.addObserver(observer);
        selector0.markTabStateInitialized();
        verify(observer).onTabStateInitialized();
        verify(mTabModel, never()).broadcastSessionRestoreComplete();

        activityController0.recreate();
        ShadowLooper.runUiThreadTasks();
        verify(mTabModel, never()).broadcastSessionRestoreComplete();
        selector0 = requestMockSelector(activityController0.get(), 0);
        ShadowLooper.runUiThreadTasks();
        verify(mTabModel, never()).broadcastSessionRestoreComplete();

        selector0.markTabStateInitialized();
        ShadowLooper.runUiThreadTasks();
        assertTrue(mSubject.isAllTabStateInitialized());
        verify(observer, times(1)).onTabStateInitialized();
        verify(observer, times(2)).onAllTabModelStateInitialized();
        verify(mTabModel, times(1)).broadcastSessionRestoreComplete();

        destroyActivity(activityController0);
    }

    @Test
    public void testActivityRecreate_NullArchivedSelector_RecoversAllTabStateInitialized() {
        MockTabModelSelector archivedSelector = setupRecreateSubject();
        ActivityController<Activity> activityController0 = createActivity();
        MockTabModelSelector selector0 = requestMockSelector(activityController0.get(), 0);
        mSubject.keepAllTabModelsLoaded(Set.of(0), mProfile);
        selector0.markTabStateInitialized();
        assertTrue(mSubject.isAllTabStateInitialized());

        mSubject.setArchivedTabModelSelector(null);
        assertTrue(mSubject.isAllTabStateInitialized());
        activityController0.recreate();
        assertFalse(mSubject.isAllTabStateInitialized());
        selector0 = requestMockSelector(activityController0.get(), 0);
        selector0.markTabStateInitialized();
        assertTrue(mSubject.isAllTabStateInitialized());

        TabWindowManager.Observer observer = mock(TabWindowManager.Observer.class);
        mSubject.addObserver(observer);
        clearInvocations(observer);
        MockTabModelSelector uninitializedArchivedSelector =
                new MockTabModelSelector(
                        mProfile, mIncognitoProfile, 0, 0, null, TabModelType.ARCHIVED);
        mSubject.setArchivedTabModelSelector(uninitializedArchivedSelector);
        assertFalse(mSubject.isAllTabStateInitialized());
        mSubject.setArchivedTabModelSelector(null);
        assertTrue(mSubject.isAllTabStateInitialized());
        verify(observer).onAllTabModelStateInitialized();
        mSubject.setArchivedTabModelSelector(archivedSelector);

        destroyActivity(activityController0);
    }

    @Test
    public void
            testActivityReparenting_TransientZeroActivityGap_ReconcilesUnrecreatedWindowToHeadless() {
        MockTabModelSelector archivedSelector = setupRecreateSubject();
        ActivityController<Activity> activityController0 = createActivity();
        MockTabModelSelector selector0 = requestMockSelector(activityController0.get(), 0);
        ActivityController<Activity> activityController1 = createActivity();
        MockTabModelSelector selector1 = requestMockSelector(activityController1.get(), 1);
        mSubject.keepAllTabModelsLoaded(Set.of(0, 1), mProfile);
        selector0.markTabStateInitialized();
        selector1.markTabStateInitialized();
        clearInvocations(mDestroyable);

        selector0.enterReparentingMode();
        selector1.enterReparentingMode();
        destroyActivity(activityController0);
        destroyActivity(activityController1);
        ShadowLooper.runUiThreadTasks();
        assertSame(archivedSelector, mSubject.getArchivedTabModelSelector());
        assertFalse(mSubject.canTabStateBeDeleted(999, /* isIncognito= */ false));

        activityController0 = createActivity();
        MockTabModelSelector reparentedSelector0 =
                requestMockSelector(activityController0.get(), 0);
        ShadowLooper.runUiThreadTasks();
        assertNull(mSubject.getTabModelSelectorById(1));

        ShadowLooper.idleMainLooper(
                TabWindowManagerImpl.RECREATION_GRACE_PERIOD_MS, TimeUnit.MILLISECONDS);
        TabModelSelector headlessSelector1 = mSubject.getTabModelSelectorById(1);
        assertNotNull(headlessSelector1);
        assertFalse(mSubject.canTabStateBeDeleted(999, /* isIncognito= */ false));
        reparentedSelector0.markTabStateInitialized();
        ((MockTabModelSelector) headlessSelector1).markTabStateInitialized();
        assertTrue(mSubject.isAllTabStateInitialized());
        assertTrue(mSubject.canTabStateBeDeleted(999, /* isIncognito= */ false));
        verify(mTabModelSelectorFactory, never()).buildHeadlessSelector(eq(0), any());
        verify(mDestroyable, never()).destroy();

        destroyActivity(activityController0);
    }

    @Test
    public void testNotifyActivityRecreating_OrphanedRecreationExpiresAndResetsState() {
        MockTabModelSelector archivedSelector = setupRecreateSubject();
        ActivityController<Activity> activityController0 = createActivity();
        MockTabModelSelector selector0 = requestMockSelector(activityController0.get(), 0);
        mSubject.keepAllTabModelsLoaded(Set.of(0, 1), mProfile);
        TabModelSelector headlessSelector1 = mSubject.getTabModelSelectorById(1);
        assertNotNull(headlessSelector1);
        selector0.markTabStateInitialized();
        ((MockTabModelSelector) headlessSelector1).markTabStateInitialized();
        clearInvocations(mDestroyable);

        // Unregistered Activity notifications must be ignored without deferring state teardown.
        var unregisteredController = createActivity();
        mSubject.notifyActivityRecreating(unregisteredController.get());
        destroyActivity(unregisteredController);

        mSubject.notifyActivityRecreating(activityController0.get());
        destroyActivity(activityController0);
        var unassignedController = createActivity();
        ShadowLooper.runUiThreadTasks();
        assertSame(headlessSelector1, mSubject.getTabModelSelectorById(1));
        assertSame(archivedSelector, mSubject.getArchivedTabModelSelector());
        assertFalse(mSubject.isAllTabStateInitialized());
        assertFalse(mSubject.canTabStateBeDeleted(999, /* isIncognito= */ false));
        assertFalse(mSubject.canTabThumbnailBeDeleted(999));
        verify(mDestroyable, never()).destroy();

        ShadowLooper.idleMainLooper(
                TabWindowManagerImpl.RECREATION_GRACE_PERIOD_MS, TimeUnit.MILLISECONDS);
        assertTrue(mSubject.getAllTabModelSelectors().isEmpty());
        assertSame(archivedSelector, mSubject.getArchivedTabModelSelector());
        assertFalse(mSubject.isAllTabStateInitialized());
        assertTrue(mSubject.canTabStateBeDeleted(999, /* isIncognito= */ false));
        assertTrue(mSubject.canTabThumbnailBeDeleted(999));
        verify(mDestroyable).destroy();

        destroyActivity(unassignedController);
        assertNull(mSubject.getArchivedTabModelSelector());
    }

    @Test
    public void testIsCleanupReady() {
        // False while archived selector is missing or uninitialized.
        assertFalse(mSubject.isCleanupReady());

        MockTabModelSelector archivedSelector =
                new MockTabModelSelector(
                        mProfile, mIncognitoProfile, 0, 0, null, TabModelType.ARCHIVED);
        mSubject.setArchivedTabModelSelector(archivedSelector);
        assertFalse(mSubject.isCleanupReady());

        ActivityController<Activity> activityController0 = createActivity();
        MockTabModelSelector selector0 = requestMockSelector(activityController0.get(), 0);
        assertFalse(mSubject.isCleanupReady());

        // False while a window selector is uninitialized even after archive initializes.
        archivedSelector.markTabStateInitialized();
        assertFalse(mSubject.isCleanupReady());

        // True once all selectors are initialized and no recreation is pending.
        selector0.markTabStateInitialized();
        assertTrue(mSubject.isCleanupReady());

        // False while a window recreation timer is pending (Activity#recreate()).
        activityController0.recreate();
        ShadowLooper.runUiThreadTasks();
        assertFalse(mSubject.isCleanupReady());

        // False while the recreated window selector is uninitialized; true once initialized.
        MockTabModelSelector recreatedSelector0 = requestMockSelector(activityController0.get(), 0);
        assertFalse(mSubject.isCleanupReady());
        recreatedSelector0.markTabStateInitialized();
        assertTrue(mSubject.isCleanupReady());

        // False while a recreation timer triggered by notifyActivityRecreating() is pending.
        mSubject.notifyActivityRecreating(activityController0.get());
        destroyActivity(activityController0);
        ShadowLooper.runUiThreadTasks();
        assertFalse(mSubject.isCleanupReady());

        ActivityController<Activity> activityController1 = createActivity();
        MockTabModelSelector replacementSelector0 =
                requestMockSelector(activityController1.get(), 0);
        assertFalse(mSubject.isCleanupReady());
        replacementSelector0.markTabStateInitialized();
        assertTrue(mSubject.isCleanupReady());

        destroyActivity(activityController1);
    }

    @Test
    public void
            testStaggeredMultiWindowRecreation_TransitionsExpiredWindowThenResetsOnLastExpiry() {
        MockTabModelSelector archivedSelector = setupRecreateSubject();
        ActivityController<Activity> activityController0 = createActivity();
        MockTabModelSelector selector0 = requestMockSelector(activityController0.get(), 0);
        ActivityController<Activity> activityController1 = createActivity();
        MockTabModelSelector selector1 = requestMockSelector(activityController1.get(), 1);
        mSubject.keepAllTabModelsLoaded(Set.of(0, 1), mProfile);

        selector0.enterReparentingMode();
        destroyActivity(activityController0);
        ShadowLooper.idleMainLooper(2000, TimeUnit.MILLISECONDS);
        selector1.enterReparentingMode();
        destroyActivity(activityController1);

        ShadowLooper.idleMainLooper(
                TabWindowManagerImpl.RECREATION_GRACE_PERIOD_MS - 2000, TimeUnit.MILLISECONDS);
        assertNotNull(mSubject.getTabModelSelectorById(0));
        assertNull(mSubject.getTabModelSelectorById(1));
        assertSame(archivedSelector, mSubject.getArchivedTabModelSelector());

        ShadowLooper.idleMainLooper(2000, TimeUnit.MILLISECONDS);
        assertTrue(mSubject.getAllTabModelSelectors().isEmpty());
        assertNull(mSubject.getArchivedTabModelSelector());
    }

    @Test
    public void testForProfile_getAllTabModels() {
        TestProfile regularA = TestProfile.createRegular("Profile 1");
        TestProfile regularB = TestProfile.createRegular("Profile 2");
        TestProfile otrA = TestProfile.createIncognito(regularA);
        TestProfile otrB = TestProfile.createIncognito(regularB);

        MockTabModel standardRegA = new MockTabModel(regularA, null);
        MockTabModel standardOtrA = new MockTabModel(otrA, null);
        MockTabModel headlessRegA = new MockTabModel(regularA, null, TabModelType.HEADLESS);
        MockTabModel headlessOtrA = new MockTabModel(otrA, null, TabModelType.HEADLESS);
        MockTabModel standardRegB = new MockTabModel(regularB, null);
        MockTabModel standardOtrB = new MockTabModel(otrB, null);

        TabModelSelector selectorStandardA = createSelectorWithModels(standardRegA, standardOtrA);
        TabModelSelector selectorHeadlessA = createSelectorWithModels(headlessRegA, headlessOtrA);
        TabModelSelector selectorStandardB = createSelectorWithModels(standardRegB, standardOtrB);
        TabModelSelector selectorStubA =
                createSelectorWithModels(
                        new StubTabModel(false, regularA), new StubTabModel(true, otrA));
        TabModelSelector selectorEmpty =
                createSelectorWithModels(
                        EmptyTabModel.getInstance(false), EmptyTabModel.getInstance(true));

        ActivityController<Activity> activityController = createActivity();
        Activity activity = activityController.get();
        when(mTabModelSelectorFactory.buildTabbedSelector(
                        eq(activity), any(), any(), any(), any(), anyInt()))
                .thenReturn(selectorStandardA);
        when(mTabModelSelectorFactory.buildHeadlessSelector(eq(1), any()))
                .thenReturn(Pair.create(selectorHeadlessA, mDestroyable));
        when(mTabModelSelectorFactory.buildHeadlessSelector(eq(2), any()))
                .thenReturn(Pair.create(selectorStandardB, mDestroyable));
        when(mTabModelSelectorFactory.buildHeadlessSelector(eq(3), any()))
                .thenReturn(Pair.create(selectorStubA, mDestroyable));
        when(mTabModelSelectorFactory.buildHeadlessSelector(eq(4), any()))
                .thenReturn(Pair.create(selectorEmpty, mDestroyable));

        TabWindowManagerImpl tabWindowManager = createTabWindowManager(mTabModelSelectorFactory);
        tabWindowManager.requestSelector(
                activity,
                mModalDialogManager,
                mProfileProviderSupplier,
                mTabCreatorManager,
                mNextTabPolicySupplier,
                mMismatchedIndicesHandler0,
                0,
                SupportedProfileType.MIXED);
        tabWindowManager.requestSelectorWithoutActivity(1, regularA);
        tabWindowManager.requestSelectorWithoutActivity(2, regularB);
        tabWindowManager.requestSelectorWithoutActivity(3, regularA);
        tabWindowManager.requestSelectorWithoutActivity(4, regularA);
        tabWindowManager.setArchivedTabModelSelector(
                new MockTabModelSelector(regularA, otrA, 0, 0, null));
        tabWindowManager.registerCustomTabsTabModelSelector(
                99, new MockTabModelSelector(regularA, otrA, 0, 0, null));

        List<TabModel> modelsRegA = tabWindowManager.forProfile(regularA).getAllTabModels();
        assertEquals(2, modelsRegA.size());
        assertEquals(Set.of(standardRegA, headlessRegA), new HashSet<>(modelsRegA));
        assertEquals(
                List.of(standardRegB), tabWindowManager.forProfile(regularB).getAllTabModels());

        List<TabModel> modelsOtrA = tabWindowManager.forProfile(otrA).getAllTabModels();
        assertEquals(2, modelsOtrA.size());
        assertEquals(Set.of(standardOtrA, headlessOtrA), new HashSet<>(modelsOtrA));
        assertEquals(List.of(standardOtrB), tabWindowManager.forProfile(otrB).getAllTabModels());

        destroyActivity(activityController);
    }

    @Test
    public void testForProfile_getTabModelByWindowId() {
        TestProfile regularA = TestProfile.createRegular("Profile 1");
        TestProfile regularB = TestProfile.createRegular("Profile 2");
        TestProfile otrA = TestProfile.createIncognito(regularA);

        MockTabModel standardRegA = new MockTabModel(regularA, null);
        MockTabModel uninitRegA = new MockTabModel(regularA, null, TabModelType.HEADLESS);

        TabModelSelector selectorStandardA =
                createInitializedSelector(standardRegA, new MockTabModel(otrA, null));
        TabModelSelector selectorUninitA =
                createSelectorWithModels(uninitRegA, EmptyTabModel.getInstance(true));
        TabModelSelector selectorStubA =
                createInitializedSelector(
                        new StubTabModel(false, regularA), new StubTabModel(true, otrA));
        TabModelSelector selectorEmpty =
                createInitializedSelector(
                        EmptyTabModel.getInstance(false), EmptyTabModel.getInstance(true));

        when(mTabModelSelectorFactory.buildHeadlessSelector(eq(1), any()))
                .thenReturn(Pair.create(selectorStandardA, mDestroyable));
        when(mTabModelSelectorFactory.buildHeadlessSelector(eq(2), any()))
                .thenReturn(Pair.create(selectorUninitA, mDestroyable));
        when(mTabModelSelectorFactory.buildHeadlessSelector(eq(3), any()))
                .thenReturn(Pair.create(selectorStubA, mDestroyable));
        when(mTabModelSelectorFactory.buildHeadlessSelector(eq(4), any()))
                .thenReturn(Pair.create(selectorEmpty, mDestroyable));

        TabWindowManagerImpl tabWindowManager = createTabWindowManager(mTabModelSelectorFactory);
        for (int windowId = 1; windowId <= 4; windowId++) {
            tabWindowManager.requestSelectorWithoutActivity(windowId, regularA);
        }

        ProfileTabWindowLookup lookupRegA = tabWindowManager.forProfile(regularA);
        assertSame(standardRegA, lookupRegA.getTabModelByWindowId(1));
        assertNull(tabWindowManager.forProfile(regularB).getTabModelByWindowId(1));
        // Uninitialized selectors still return their non-empty TabModel so callers can inspect
        // TabModel#isTabStateInitialized().
        assertSame(uninitRegA, lookupRegA.getTabModelByWindowId(2));
        assertNull(lookupRegA.getTabModelByWindowId(3));
        assertNull(lookupRegA.getTabModelByWindowId(4));
        assertNull(lookupRegA.getTabModelByWindowId(INVALID_WINDOW_ID));
    }

    @Test
    public void testForProfile_afterProfileShutdown_returnsSafeDefaults() {
        MockTabModel model = createModelWithGroup(mProfile, GROUP_ID, null);
        MockTab tab = model.addTab(42);
        TabModelSelector selector =
                createInitializedSelector(model, EmptyTabModel.getInstance(true));
        when(mTabModelSelectorFactory.buildHeadlessSelector(eq(1), any()))
                .thenReturn(Pair.create(selector, mDestroyable));
        TabWindowManagerImpl tabWindowManager = createTabWindowManager(mTabModelSelectorFactory);
        tabWindowManager.requestSelectorWithoutActivity(1, mProfile);

        ProfileTabWindowLookup lookup = tabWindowManager.forProfile(mProfile);
        assertEquals(List.of(model), lookup.getAllTabModels());
        assertSame(model, lookup.getTabModelByWindowId(1));
        assertEquals(1, lookup.findWindowIdForTabGroup(GROUP_ID));
        assertSame(tab, lookup.getTabById(tab.getId()));
        assertSame(tab, lookup.getTabById(tab.getId(), 1));

        when(mProfile.shutdownStarted()).thenReturn(true);
        assertTrue(lookup.getAllTabModels().isEmpty());
        assertNull(lookup.getTabModelByWindowId(1));
        assertEquals(INVALID_WINDOW_ID, lookup.findWindowIdForTabGroup(GROUP_ID));
        assertNull(lookup.getTabById(tab.getId()));
        assertNull(lookup.getTabById(tab.getId(), 1));
    }

    @Test
    public void testKeepAllTabModelsLoaded_orphanSweepChecksEveryLoadedSelector() {
        TabGroupSyncServiceFactory.setForTesting(mTabGroupSyncService);
        TabGroupId orphanGroupId = TabGroupId.generateNew();
        SavedTabGroup backgroundGroup = createSavedGroup("sync-bg", GROUP_ID);
        SavedTabGroup orphanGroup = createSavedGroup("sync-orphan", orphanGroupId);
        when(mTabGroupSyncService.getAllGroupIds())
                .thenReturn(new String[] {"sync-bg", "sync-orphan"});
        when(mTabGroupSyncService.getGroup("sync-bg")).thenReturn(backgroundGroup);
        when(mTabGroupSyncService.getGroup("sync-orphan")).thenReturn(orphanGroup);

        TestProfile regularA = TestProfile.createRegular("Default");
        TestProfile regularB = TestProfile.createRegular("Profile 1");
        AtomicInteger profileABroadcasts = new AtomicInteger();
        TabModel modelA = mock(TabModel.class);
        TabModel modelB = mock(TabModel.class);
        TabModel backgroundModel = mock(TabModel.class);
        Answer<Void> countBroadcast =
                inv -> {
                    profileABroadcasts.incrementAndGet();
                    return null;
                };
        doAnswer(countBroadcast).when(modelA).broadcastSessionRestoreComplete();
        doAnswer(countBroadcast).when(backgroundModel).broadcastSessionRestoreComplete();
        when(backgroundModel.containsTabGroup(GROUP_ID)).thenReturn(true);

        TabModelSelector selectorA =
                createInitializedSelector(modelA, EmptyTabModel.getInstance(true));
        TabModelSelector selectorB =
                createInitializedSelector(modelB, EmptyTabModel.getInstance(true));
        TabModelSelector backgroundSelector =
                createInitializedSelector(backgroundModel, EmptyTabModel.getInstance(true));
        when(backgroundSelector.getProfile(false)).thenReturn(regularA);
        when(mTabModelSelectorFactory.buildHeadlessSelector(eq(3), eq(regularA)))
                .thenReturn(Pair.create(backgroundSelector, mDestroyable));

        ActivityController<Activity> controllerA = createActivity();
        ActivityController<Activity> controllerB = createActivity();
        TabWindowManagerImpl tabWindowManager = createTabWindowManager(mTabModelSelectorFactory);
        requestTabbedSelector(tabWindowManager, controllerA.get(), regularA, selectorA, 0);
        requestTabbedSelector(tabWindowManager, controllerB.get(), regularB, selectorB, 1);

        // Both profiles pass the global set of persisted windows; window 3 is loaded headlessly
        // under Default, and both profiles' orphan sweeps check every loaded selector so GROUP_ID
        // stays mapped while the truly orphaned group is unmapped.
        Set<Integer> allWindowIds = new LinkedHashSet<>(List.of(0, 1, 3));
        tabWindowManager.keepAllTabModelsLoaded(allWindowIds, regularA);
        RobolectricUtil.runAllBackgroundAndUi();
        tabWindowManager.keepAllTabModelsLoaded(allWindowIds, regularB);
        RobolectricUtil.runAllBackgroundAndUi();

        assertEquals(1, profileABroadcasts.get());
        verify(modelB).broadcastSessionRestoreComplete();
        verify(modelA, times(2)).getAllTabGroupIds();
        verify(mTabGroupSyncService, never())
                .removeLocalTabGroupMapping(eq(backgroundGroup.localId), anyInt());
        verify(mTabGroupSyncService, times(2))
                .removeLocalTabGroupMapping(eq(orphanGroup.localId), anyInt());

        tabWindowManager.destroy();
        destroyActivity(controllerB);
        destroyActivity(controllerA);
    }

    @Test
    public void testKeepAllTabModelsLoaded_pendingRecreationGatingAcrossProfiles() {
        TabGroupSyncServiceFactory.setForTesting(mTabGroupSyncService);
        SavedTabGroup orphanGroup = createSavedGroup("sync-orphan", GROUP_ID);
        when(mTabGroupSyncService.getAllGroupIds()).thenReturn(new String[] {"sync-orphan"});
        when(mTabGroupSyncService.getGroup("sync-orphan")).thenReturn(orphanGroup);

        TestProfile regularA = TestProfile.createRegular("Default");
        TestProfile regularB = TestProfile.createRegular("Profile 1");
        TabModel modelA = mock(TabModel.class);
        TabModel modelB = mock(TabModel.class);
        TabModelSelector selectorA =
                createInitializedSelector(modelA, EmptyTabModel.getInstance(true));
        TabModelSelector selectorB =
                createInitializedSelector(modelB, EmptyTabModel.getInstance(true));

        ActivityController<Activity> controllerA = createActivity();
        ActivityController<Activity> controllerB = createActivity();
        TabWindowManagerImpl tabWindowManager = createTabWindowManager(mTabModelSelectorFactory);
        requestTabbedSelector(tabWindowManager, controllerA.get(), regularA, selectorA, 0);
        requestTabbedSelector(tabWindowManager, controllerB.get(), regularB, selectorB, 1);

        // Start recreation on Profile A's window 0.
        tabWindowManager.notifyActivityRecreating(controllerA.get());
        destroyActivity(controllerA);

        tabWindowManager.keepAllTabModelsLoaded(Set.of(0), regularA);
        tabWindowManager.keepAllTabModelsLoaded(Set.of(1), regularB);
        RobolectricUtil.runAllBackgroundAndUi();

        // Profile B broadcasts independently while Profile A is recreating, but global orphan
        // cleanup waits until no window is mid-recreation.
        verify(modelB).broadcastSessionRestoreComplete();
        verify(modelA, never()).broadcastSessionRestoreComplete();
        verify(mTabGroupSyncService, never()).removeLocalTabGroupMapping(any(), anyInt());

        // Reattaching window 0 completes Profile A's broadcast and triggers the orphan sweep.
        ActivityController<Activity> replacementA = createActivity();
        TabModelSelector replacementSelectorA =
                createInitializedSelector(modelA, EmptyTabModel.getInstance(true));
        requestTabbedSelector(
                tabWindowManager, replacementA.get(), regularA, replacementSelectorA, 0);
        RobolectricUtil.runAllBackgroundAndUi();

        verify(modelA).broadcastSessionRestoreComplete();
        verify(mTabGroupSyncService, times(2))
                .removeLocalTabGroupMapping(eq(orphanGroup.localId), anyInt());

        tabWindowManager.destroy();
        destroyActivity(controllerB);
        destroyActivity(replacementA);
    }

    @Test
    public void testKeepAllTabModelsLoaded_unknownOwnerPendingRecreationBlocksAllProfiles() {
        TestProfile regularA = TestProfile.createRegular("Default");
        TestProfile regularB = TestProfile.createRegular("Profile 1");
        TabModel modelB = mock(TabModel.class);
        TabModelSelector selectorA =
                createSelectorWithModels(
                        EmptyTabModel.getInstance(false), EmptyTabModel.getInstance(true));
        TabModelSelector selectorB =
                createInitializedSelector(modelB, EmptyTabModel.getInstance(true));

        ActivityController<Activity> controllerA = createActivity();
        ActivityController<Activity> controllerB = createActivity();
        TabWindowManagerImpl tabWindowManager = createTabWindowManager(mTabModelSelectorFactory);
        requestTabbedSelector(
                tabWindowManager, controllerA.get(), new OneshotSupplierImpl<>(), selectorA, 0);
        requestTabbedSelector(tabWindowManager, controllerB.get(), regularB, selectorB, 1);

        // Recreating window 0 before its ProfileProvider resolves leaves mProfile == null, which
        // must conservatively block Profile B's restore-complete broadcast until window 0 settles.
        tabWindowManager.notifyActivityRecreating(controllerA.get());
        destroyActivity(controllerA);

        tabWindowManager.keepAllTabModelsLoaded(Set.of(1), regularB);
        RobolectricUtil.runAllBackgroundAndUi();
        verify(modelB, never()).broadcastSessionRestoreComplete();

        ActivityController<Activity> replacementA = createActivity();
        TabModelSelector resolvedA =
                createSelectorWithModels(mock(TabModel.class), EmptyTabModel.getInstance(true));
        requestTabbedSelector(tabWindowManager, replacementA.get(), regularA, resolvedA, 0);
        RobolectricUtil.runAllBackgroundAndUi();
        verify(modelB).broadcastSessionRestoreComplete();

        tabWindowManager.destroy();
        destroyActivity(controllerB);
        destroyActivity(replacementA);
    }

    @Test
    public void testDestroyActivity_spawnsHeadlessUnderOwningProfileEvenBeforeProfileKeepAll() {
        TestProfile regularA = TestProfile.createRegular("Default");
        TestProfile regularB = TestProfile.createRegular("Profile 1");
        MockTabModelSelector selectorA =
                new MockTabModelSelector(
                        regularA, TestProfile.createIncognito(regularA), 0, 0, null);
        MockTabModelSelector selectorB =
                new MockTabModelSelector(
                        regularB, TestProfile.createIncognito(regularB), 0, 0, null);
        stubHeadlessSelector(1, regularB);

        ActivityController<Activity> controllerA = createActivity();
        ActivityController<Activity> controllerB = createActivity();
        TabWindowManagerImpl tabWindowManager = createTabWindowManager(mTabModelSelectorFactory);
        requestTabbedSelector(tabWindowManager, controllerA.get(), regularA, selectorA, 0);
        requestTabbedSelector(tabWindowManager, controllerB.get(), regularB, selectorB, 1);
        // Only Profile A has called keepAllTabModelsLoaded() so far.
        tabWindowManager.keepAllTabModelsLoaded(Set.of(0), regularA);

        // Destroying Profile B's window before Profile B's deferred startup runs must still spawn
        // its headless selector under Profile B (never Profile A).
        destroyActivity(controllerB);
        verify(mTabModelSelectorFactory).buildHeadlessSelector(1, regularB);
        verify(mTabModelSelectorFactory, never()).buildHeadlessSelector(1, regularA);

        destroyActivity(controllerA);
    }

    @Test
    public void testAbandonedRecreation_multiProfileSpawnsOwningHeadless() {
        TestProfile regularA = TestProfile.createRegular("Default");
        TestProfile regularB = TestProfile.createRegular("Profile 1");
        MockTabModelSelector selectorA =
                new MockTabModelSelector(
                        regularA, TestProfile.createIncognito(regularA), 0, 0, null);
        MockTabModelSelector selectorB =
                new MockTabModelSelector(
                        regularB, TestProfile.createIncognito(regularB), 0, 0, null);
        stubHeadlessSelector(1, regularB);

        TabWindowManagerImpl tabWindowManager = createTabWindowManager(mTabModelSelectorFactory);
        ActivityController<Activity> controllerA = createActivity();
        TaskIdActivity.sNextTaskId = 42;
        ActivityController<TaskIdActivity> controllerB =
                Robolectric.buildActivity(TaskIdActivity.class).setup();
        requestTabbedSelector(tabWindowManager, controllerA.get(), regularA, selectorA, 0);
        requestTabbedSelector(tabWindowManager, controllerB.get(), regularB, selectorB, 1);
        tabWindowManager.keepAllTabModelsLoaded(Set.of(0), regularA);

        // Start recreation on Profile B's window, then abandon it via finishing replacement.
        tabWindowManager.notifyActivityRecreating(controllerB.get());
        controllerB.pause().stop().destroy();
        verify(mTabModelSelectorFactory, never()).buildHeadlessSelector(eq(1), any());

        TaskIdActivity.sNextTaskId = 42;
        ActivityController<TaskIdActivity> abandonedReplacement =
                Robolectric.buildActivity(TaskIdActivity.class).setup();
        abandonedReplacement.get().finish();
        abandonedReplacement.pause().stop().destroy();

        verify(mTabModelSelectorFactory).buildHeadlessSelector(1, regularB);
        verify(mTabModelSelectorFactory, never()).buildHeadlessSelector(1, regularA);

        destroyActivity(controllerA);
    }

    @Test
    public void testUnresolvedProfileProvider_skipsHeadlessBeforeResolutionAndReloadsAfter() {
        TestProfile regularA = TestProfile.createRegular("Default");
        TestProfile regularB = TestProfile.createRegular("Profile 1");
        MockTabModelSelector selectorA =
                new MockTabModelSelector(
                        regularA, TestProfile.createIncognito(regularA), 0, 0, null);
        TabModelSelector selectorB =
                createSelectorWithModels(
                        EmptyTabModel.getInstance(false), EmptyTabModel.getInstance(true));
        TabModelSelector selectorC =
                createSelectorWithModels(
                        EmptyTabModel.getInstance(false), EmptyTabModel.getInstance(true));
        stubHeadlessSelector(2, regularB);

        ActivityController<Activity> controllerA = createActivity();
        ActivityController<Activity> controllerB = createActivity();
        ActivityController<Activity> controllerC = createActivity();
        TabWindowManagerImpl tabWindowManager = createTabWindowManager(mTabModelSelectorFactory);
        requestTabbedSelector(tabWindowManager, controllerA.get(), regularA, selectorA, 0);
        tabWindowManager.keepAllTabModelsLoaded(Set.of(0), regularA);

        // Destroy before ProfileProvider resolves: must not spawn headless under Profile A.
        requestTabbedSelector(
                tabWindowManager, controllerB.get(), new OneshotSupplierImpl<>(), selectorB, 1);
        destroyActivity(controllerB);
        verify(mTabModelSelectorFactory, never()).buildHeadlessSelector(eq(1), any());

        // Resolve asynchronously before destroy: must spawn headless under Profile B.
        ProfileProvider providerB = mock(ProfileProvider.class);
        when(providerB.getOriginalProfile()).thenReturn(regularB);
        OneshotSupplierImpl<ProfileProvider> supplierC = new OneshotSupplierImpl<>();
        requestTabbedSelector(tabWindowManager, controllerC.get(), supplierC, selectorC, 2);
        supplierC.set(providerB);
        RobolectricUtil.runAllBackgroundAndUi();
        destroyActivity(controllerC);
        verify(mTabModelSelectorFactory).buildHeadlessSelector(2, regularB);

        destroyActivity(controllerA);
    }

    @Test
    public void testKeepAllTabModelsLoaded_unknownOwnerSkipHoldsBackCleanupUntilReload() {
        setupRecreateSubject();
        TabWindowManager.Observer observer = mock(TabWindowManager.Observer.class);
        mSubject.addObserver(observer);
        ActivityController<Activity> controller0 = createActivity();
        MockTabModelSelector selector0 = requestMockSelector(controller0.get(), 0);
        // Window 1 is torn down before its ProfileProvider resolves, so its owner stays unknown.
        ActivityController<Activity> controller1 = createActivity();
        requestTabbedSelector(
                mSubject,
                controller1.get(),
                new OneshotSupplierImpl<>(),
                createSelectorWithModels(mock(TabModel.class), EmptyTabModel.getInstance(true)),
                1);
        mSubject.keepAllTabModelsLoaded(Set.of(0, 1), mProfile);
        selector0.markTabStateInitialized();

        destroyActivity(controller1);
        RobolectricUtil.runAllBackgroundAndUi();

        // Window 0 still gets restore-complete, but window 1 stays unloaded, so cleanup that
        // needs every window loaded must not run.
        verify(mTabModelSelectorFactory, never()).buildHeadlessSelector(eq(1), any());
        verify(mTabModel).broadcastSessionRestoreComplete();
        verify(observer, never()).onTabStateInitialized();
        assertFalse(mSubject.isAllTabStateInitialized());
        verify(mTabGroupSyncService, never()).getAllGroupIds();
        verify(mTabModel, never()).getAllTabGroupIds();

        // A colliding request for window 0 must take unused slot 2, not skipped slot 1.
        ActivityController<Activity> collidingController = createActivity();
        requestMockSelector(collidingController.get(), 0);
        assertEquals(2, mSubject.getIdForWindow(collidingController.get()));
        destroyActivity(collidingController);
        assertTrue(mSubject.shutdownIfHeadless(2));

        // Loading window 1 again clears its skip, so the held back cleanup runs.
        ((MockTabModelSelector) mSubject.requestSelectorWithoutActivity(1, mProfile))
                .markTabStateInitialized();
        RobolectricUtil.runAllBackgroundAndUi();
        verify(observer).onTabStateInitialized();
        assertTrue(mSubject.isAllTabStateInitialized());
        verify(mTabGroupSyncService).getAllGroupIds();
        verify(mTabModel).getAllTabGroupIds();

        destroyActivity(controller0);
    }

    @Test
    public void testKeepAllTabModelsLoaded_syncThenAsyncWindowDoesNotFireInitializedEarly() {
        TestProfile regularA = TestProfile.createRegular("Default");
        TabModel model0 = mock(TabModel.class);
        TabModel model1 = mock(TabModel.class);

        TabModelSelector selector0 =
                createInitializedSelector(model0, EmptyTabModel.getInstance(true));
        TabModelSelector selector1 =
                createSelectorWithModels(model1, EmptyTabModel.getInstance(true));
        when(selector0.getProfile(false)).thenReturn(regularA);
        when(selector1.getProfile(false)).thenReturn(regularA);

        when(mTabModelSelectorFactory.buildHeadlessSelector(eq(0), eq(regularA)))
                .thenReturn(Pair.create(selector0, mDestroyable));
        when(mTabModelSelectorFactory.buildHeadlessSelector(eq(1), eq(regularA)))
                .thenReturn(Pair.create(selector1, mDestroyable));

        TabWindowManagerImpl tabWindowManager = createTabWindowManager(mTabModelSelectorFactory);
        TabWindowManager.Observer observer = mock(TabWindowManager.Observer.class);
        tabWindowManager.addObserver(observer);

        tabWindowManager.keepAllTabModelsLoaded(new LinkedHashSet<>(List.of(0, 1)), regularA);
        RobolectricUtil.runAllBackgroundAndUi();

        verify(model0, never()).broadcastSessionRestoreComplete();
        verify(model1, never()).broadcastSessionRestoreComplete();
        verify(observer, never()).onTabStateInitialized();
    }

    @Test
    public void testAsyncProfileProviderResolution_unblocksOtherProfileBroadcast() {
        TabGroupSyncServiceFactory.setForTesting(mTabGroupSyncService);
        SavedTabGroup orphanGroup = createSavedGroup("sync-orphan", GROUP_ID);
        when(mTabGroupSyncService.getAllGroupIds()).thenReturn(new String[] {"sync-orphan"});
        when(mTabGroupSyncService.getGroup("sync-orphan")).thenReturn(orphanGroup);

        TestProfile regularA = TestProfile.createRegular("Default");
        TestProfile regularB = TestProfile.createRegular("Profile 1");
        TabModel modelB = mock(TabModel.class);
        TabModelSelector selectorA =
                createSelectorWithModels(mock(TabModel.class), EmptyTabModel.getInstance(true));
        TabModelSelector selectorB =
                createInitializedSelector(modelB, EmptyTabModel.getInstance(true));

        ActivityController<Activity> controllerA = createActivity();
        ActivityController<Activity> controllerB = createActivity();
        TabWindowManagerImpl tabWindowManager = createTabWindowManager(mTabModelSelectorFactory);
        OneshotSupplierImpl<ProfileProvider> supplierA = new OneshotSupplierImpl<>();
        requestTabbedSelector(tabWindowManager, controllerA.get(), supplierA, selectorA, 0);
        requestTabbedSelector(tabWindowManager, controllerB.get(), regularB, selectorB, 1);

        // Unresolved uninitialized selectorA blocks Profile B's broadcast.
        tabWindowManager.keepAllTabModelsLoaded(Set.of(1), regularB);
        RobolectricUtil.runAllBackgroundAndUi();
        verify(modelB, never()).broadcastSessionRestoreComplete();
        verify(mTabGroupSyncService, never()).removeLocalTabGroupMapping(any(), anyInt());

        // Resolving supplierA to Profile A unblocks Profile B immediately while selectorA stays
        // uninitialized; global orphan cleanup continues waiting for selectorA.
        ProfileProvider providerA = mock(ProfileProvider.class);
        when(providerA.getOriginalProfile()).thenReturn(regularA);
        supplierA.set(providerA);
        RobolectricUtil.runAllBackgroundAndUi();
        verify(modelB).broadcastSessionRestoreComplete();
        verify(mTabGroupSyncService, never()).removeLocalTabGroupMapping(any(), anyInt());

        tabWindowManager.destroy();
        destroyActivity(controllerB);
        destroyActivity(controllerA);
    }

    @Test
    public void testShutdownProfile_prunedFromKeepLoadedAndSkipsHeadlessReload() {
        Profile regularA = mock(Profile.class);
        TestProfile regularB = TestProfile.createRegular("Profile 1");
        TabModel modelA = mock(TabModel.class);
        TabModel modelB = mock(TabModel.class);
        TabModelSelector selectorA =
                createInitializedSelector(modelA, EmptyTabModel.getInstance(true));
        TabModelSelector selectorB =
                createSelectorWithModels(modelB, EmptyTabModel.getInstance(true));

        ActivityController<Activity> controllerA = createActivity();
        ActivityController<Activity> controllerB = createActivity();
        TabWindowManagerImpl tabWindowManager = createTabWindowManager(mTabModelSelectorFactory);
        TabWindowManager.Observer observer = mock(TabWindowManager.Observer.class);
        tabWindowManager.addObserver(observer);
        requestTabbedSelector(tabWindowManager, controllerA.get(), regularA, selectorA, 0);
        requestTabbedSelector(tabWindowManager, controllerB.get(), regularB, selectorB, 1);

        // Only Default opts into keep-loaded mode while uninitialized selectorB holds global
        // readiness back; Default then starts shutting down before selectorB resolves.
        tabWindowManager.keepAllTabModelsLoaded(Set.of(0), regularA);
        when(regularA.shutdownStarted()).thenReturn(true);

        // Destroying Profile 1's window makes selectorA the sole (already-initialized) window:
        // Default must be pruned from keep-loaded mode, skipping headless reload,
        // mTabStateInitialized, broadcastSessionRestoreComplete, and visual-data cleanup.
        destroyActivity(controllerB);
        RobolectricUtil.runAllBackgroundAndUi();
        verify(mTabModelSelectorFactory, never()).buildHeadlessSelector(eq(1), any());
        verify(observer, never()).onTabStateInitialized();
        verify(modelA, never()).broadcastSessionRestoreComplete();
        verify(modelA, never()).getAllTabGroupIds();

        destroyActivity(controllerA);
    }

    @Test
    public void
            testShutdownProfile_ignoredByKeepAllAndSkipsHeadlessReloadWhileOtherProfileActive() {
        TestProfile regularA = TestProfile.createRegular("Default");
        Profile regularB = mock(Profile.class);
        TabModelSelector selectorA =
                createInitializedSelector(mock(TabModel.class), EmptyTabModel.getInstance(true));
        TabModelSelector selectorB =
                createInitializedSelector(mock(TabModel.class), EmptyTabModel.getInstance(true));

        ActivityController<Activity> controllerA = createActivity();
        ActivityController<Activity> controllerB = createActivity();
        TabWindowManagerImpl tabWindowManager = createTabWindowManager(mTabModelSelectorFactory);
        requestTabbedSelector(tabWindowManager, controllerA.get(), regularA, selectorA, 0);
        requestTabbedSelector(tabWindowManager, controllerB.get(), regularB, selectorB, 1);
        tabWindowManager.keepAllTabModelsLoaded(Set.of(0), regularA);

        when(regularB.shutdownStarted()).thenReturn(true);
        tabWindowManager.keepAllTabModelsLoaded(Set.of(2), regularB);
        verify(mTabModelSelectorFactory, never()).buildHeadlessSelector(eq(2), any());

        destroyActivity(controllerB);
        verify(mTabModelSelectorFactory, never()).buildHeadlessSelector(eq(1), any());

        destroyActivity(controllerA);
    }

    @Test
    public void testKeepAllTabModelsLoaded_incognitoOnlyWindowDefersBroadcastUntilRegularWindow() {
        TabGroupSyncServiceFactory.setForTesting(mTabGroupSyncService);
        when(mTabGroupSyncService.getAllGroupIds()).thenReturn(new String[0]);
        TestProfile regularA = TestProfile.createRegular("Default");
        TabModel incognitoStubRegular = new StubTabModel(/* isIncognito= */ false, regularA);
        TabModel regularModel = mock(TabModel.class);
        TabModelSelector incognitoOnlySelector =
                createInitializedSelector(incognitoStubRegular, EmptyTabModel.getInstance(true));
        TabModelSelector regularSelector =
                createInitializedSelector(regularModel, EmptyTabModel.getInstance(true));

        ActivityController<Activity> incognitoController = createActivity();
        ActivityController<Activity> regularController = createActivity();
        TabWindowManagerImpl tabWindowManager = createTabWindowManager(mTabModelSelectorFactory);
        requestTabbedSelector(
                tabWindowManager, incognitoController.get(), regularA, incognitoOnlySelector, 0);

        // An Incognito-only window uses StubTabModel (an EmptyTabModel) for its regular model, so
        // restore-complete must stay pending until a regular window initializes for that profile.
        tabWindowManager.keepAllTabModelsLoaded(Set.of(0), regularA);
        RobolectricUtil.runAllBackgroundAndUi();

        requestTabbedSelector(
                tabWindowManager, regularController.get(), regularA, regularSelector, 1);
        RobolectricUtil.runAllBackgroundAndUi();
        verify(regularModel).broadcastSessionRestoreComplete();

        tabWindowManager.destroy();
        destroyActivity(regularController);
        destroyActivity(incognitoController);
    }

    @Test
    public void testOnProfileDestroyed_shutsDownOwnedHeadlessSelectorsAndHoldsBackCleanup() {
        doReturn(true).when(mArchivedTabModelSelector).isTabStateInitialized();
        Profile regularA = mock(Profile.class);
        Profile regularB = mock(Profile.class);
        TabModel modelA = mock(TabModel.class);
        Destroyable destroyableA = mock(Destroyable.class);
        Destroyable destroyableB = mock(Destroyable.class);
        TabModelSelector selectorA =
                createInitializedSelector(modelA, EmptyTabModel.getInstance(true));
        TabModelSelector headlessA =
                createInitializedSelector(mock(TabModel.class), EmptyTabModel.getInstance(true));
        when(headlessA.getProfile(false)).thenReturn(regularA);
        TabModelSelector headlessB =
                createInitializedSelector(mock(TabModel.class), EmptyTabModel.getInstance(true));
        when(headlessB.getProfile(false)).thenReturn(regularB);
        when(mTabModelSelectorFactory.buildHeadlessSelector(eq(1), eq(regularA)))
                .thenReturn(Pair.create(headlessA, destroyableA));
        when(mTabModelSelectorFactory.buildHeadlessSelector(eq(2), eq(regularB)))
                .thenReturn(Pair.create(headlessB, destroyableB));

        ActivityController<Activity> controllerA = createActivity();
        TabWindowManagerImpl tabWindowManager = createTabWindowManager(mTabModelSelectorFactory);
        tabWindowManager.setArchivedTabModelSelector(mArchivedTabModelSelector);
        requestTabbedSelector(tabWindowManager, controllerA.get(), regularA, selectorA, 0);
        tabWindowManager.keepAllTabModelsLoaded(Set.of(1), regularA);
        tabWindowManager.keepAllTabModelsLoaded(Set.of(2), regularB);
        assertTrue(tabWindowManager.isAllTabStateInitialized());

        // Native marks shutdown before notifying Java observers.
        when(regularB.shutdownStarted()).thenReturn(true);
        ProfileManager.onProfileDestroyed(regularB);
        verify(destroyableB).destroy();
        verify(destroyableA, never()).destroy();
        assertNull(tabWindowManager.getTabModelSelectorById(2));

        // Window 2 stays persisted, so cleanup that needs every window loaded stays held back.
        assertFalse(tabWindowManager.isAllTabStateInitialized());
        RobolectricUtil.runAllBackgroundAndUi();
        verify(modelA, never()).getAllTabGroupIds();

        destroyActivity(controllerA);
    }

    @Test
    public void testRecreationExpiry_destroyedOwnerWindowHoldsBackCleanup() {
        assertRecreationExpiryAfterOwnerDestroyedHoldsBackCleanup(
                /* ownerIsSoleKeepLoadedProfile= */ false);
    }

    @Test
    public void testRecreationExpiry_soleKeepLoadedOwnerDestroyedHoldsBackCleanup() {
        assertRecreationExpiryAfterOwnerDestroyedHoldsBackCleanup(
                /* ownerIsSoleKeepLoadedProfile= */ true);
    }

    // Destroys Profile 1 while its window waits for a replacement Activity, then lets the grace
    // period expire with Default's window still open.
    private void assertRecreationExpiryAfterOwnerDestroyedHoldsBackCleanup(
            boolean ownerIsSoleKeepLoadedProfile) {
        doReturn(true).when(mArchivedTabModelSelector).isTabStateInitialized();
        Profile regularA = mock(Profile.class);
        Profile regularB = mock(Profile.class);
        TabModelSelector selectorA =
                createInitializedSelector(mock(TabModel.class), EmptyTabModel.getInstance(true));
        TabModelSelector selectorB =
                createInitializedSelector(mock(TabModel.class), EmptyTabModel.getInstance(true));

        ActivityController<Activity> controllerA = createActivity();
        ActivityController<Activity> controllerB = createActivity();
        TabWindowManagerImpl tabWindowManager = createTabWindowManager(mTabModelSelectorFactory);
        tabWindowManager.setArchivedTabModelSelector(mArchivedTabModelSelector);
        requestTabbedSelector(tabWindowManager, controllerA.get(), regularA, selectorA, 0);
        requestTabbedSelector(tabWindowManager, controllerB.get(), regularB, selectorB, 1);
        tabWindowManager.keepAllTabModelsLoaded(
                Set.of(0, 1), ownerIsSoleKeepLoadedProfile ? regularB : regularA);
        assertTrue(tabWindowManager.isAllTabStateInitialized());

        tabWindowManager.notifyActivityRecreating(controllerB.get());
        destroyActivity(controllerB);
        when(regularB.shutdownStarted()).thenReturn(true);
        ShadowLooper.idleMainLooper(
                TabWindowManagerImpl.RECREATION_GRACE_PERIOD_MS, TimeUnit.MILLISECONDS);

        verify(mTabModelSelectorFactory, never()).buildHeadlessSelector(eq(1), any());
        assertFalse(tabWindowManager.isAllTabStateInitialized());
        destroyActivity(controllerA);
    }

    private SavedTabGroup createSavedGroup(String syncId, TabGroupId groupId) {
        SavedTabGroup group = new SavedTabGroup();
        group.syncId = syncId;
        group.localId = new LocalTabGroupId(groupId);
        return group;
    }

    private void stubHeadlessSelector(@WindowId int windowId, Profile profile) {
        TabModelSelector selector =
                createSelectorWithModels(
                        EmptyTabModel.getInstance(false), EmptyTabModel.getInstance(true));
        when(selector.getProfile(false)).thenReturn(profile);
        when(mTabModelSelectorFactory.buildHeadlessSelector(windowId, profile))
                .thenReturn(Pair.create(selector, mDestroyable));
    }

    private void requestTabbedSelector(
            TabWindowManagerImpl tabWindowManager,
            Activity activity,
            Profile owner,
            TabModelSelector selector,
            @WindowId int windowId) {
        ProfileProvider provider = mock(ProfileProvider.class);
        when(provider.getOriginalProfile()).thenReturn(owner);
        OneshotSupplierImpl<ProfileProvider> supplier = new OneshotSupplierImpl<>();
        supplier.set(provider);
        requestTabbedSelector(tabWindowManager, activity, supplier, selector, windowId);
    }

    private void requestTabbedSelector(
            TabWindowManagerImpl tabWindowManager,
            Activity activity,
            OneshotSupplierImpl<ProfileProvider> profileProviderSupplier,
            TabModelSelector selector,
            @WindowId int windowId) {
        if (mockingDetails(selector).isMock()) {
            doAnswer(
                            inv -> {
                                ProfileProvider provider = profileProviderSupplier.get();
                                return provider == null ? null : provider.getOriginalProfile();
                            })
                    .when(selector)
                    .getProfile(false);
        }
        when(mTabModelSelectorFactory.buildTabbedSelector(
                        eq(activity), any(), any(), any(), any(), anyInt()))
                .thenReturn(selector);
        tabWindowManager.requestSelector(
                activity,
                mModalDialogManager,
                profileProviderSupplier,
                mTabCreatorManager,
                mNextTabPolicySupplier,
                windowId == 0 ? mMismatchedIndicesHandler0 : mMismatchedIndicesHandler1,
                windowId,
                SupportedProfileType.MIXED);
    }

    private TabModelSelector createSelectorWithModels(
            TabModel regularModel, TabModel incognitoModel) {
        TabModelSelector selector = mock(TabModelSelector.class);
        when(selector.getModel(false)).thenReturn(regularModel);
        when(selector.getModel(true)).thenReturn(incognitoModel);
        return selector;
    }

    private TabModelSelector createInitializedSelector(
            TabModel regularModel, TabModel incognitoModel) {
        TabModelSelector selector = createSelectorWithModels(regularModel, incognitoModel);
        when(selector.isTabStateInitialized()).thenReturn(true);
        return selector;
    }

    private MockTabModel createModelWithGroup(
            Profile profile, TabGroupId activeGroupId, @Nullable TabGroupId closingGroupId) {
        MockTabModel model =
                new MockTabModel(profile, null) {
                    @Override
                    public boolean containsTabGroup(@Nullable TabGroupId tabGroupId) {
                        return activeGroupId.equals(tabGroupId);
                    }
                };
        if (closingGroupId != null) {
            MockTab closingTab = model.addTab(1);
            closingTab.setTabGroupId(closingGroupId);
        }
        return model;
    }

    @Test
    public void testOnAllWindowsDestroyed_FiresOnFinalTeardownGraceExpiryAndDestroy() {
        setupRecreateSubject();
        TabWindowManager.Observer observer = mock(TabWindowManager.Observer.class);
        mSubject.addObserver(observer);

        // Active Activity.recreate() transition must not fire onAllWindowsDestroyed().
        ActivityController<Activity> activityController0 = createActivity();
        requestMockSelector(activityController0.get(), 0);
        activityController0.recreate();
        ShadowLooper.runUiThreadTasks();
        verify(observer, never()).onAllWindowsDestroyed();

        requestMockSelector(activityController0.get(), 0);
        ShadowLooper.idleMainLooper(
                TabWindowManagerImpl.RECREATION_GRACE_PERIOD_MS, TimeUnit.MILLISECONDS);
        verify(observer, never()).onAllWindowsDestroyed();

        // Non-recreating last-activity teardown fires onAllWindowsDestroyed().
        destroyActivity(activityController0);
        verify(observer, times(1)).onAllWindowsDestroyed();

        // Orphaned recreation grace-period expiry fires onAllWindowsDestroyed() only after expiry.
        clearInvocations(observer);
        ActivityController<Activity> activityController1 = createActivity();
        requestMockSelector(activityController1.get(), 0);
        mSubject.notifyActivityRecreating(activityController1.get());
        destroyActivity(activityController1);
        ShadowLooper.runUiThreadTasks();
        verify(observer, never()).onAllWindowsDestroyed();

        ShadowLooper.idleMainLooper(
                TabWindowManagerImpl.RECREATION_GRACE_PERIOD_MS, TimeUnit.MILLISECONDS);
        verify(observer, times(1)).onAllWindowsDestroyed();

        // Abandoned recreation: unrelated finishing Activities (different task or different class)
        // do not cancel the grace timer, while a finishing replacement Activity (same task/class)
        // destroyed before requestSelector() cancels the timer and fires onAllWindowsDestroyed()
        // once immediately.
        clearInvocations(observer);
        TaskIdActivity.sNextTaskId = 10;
        ActivityController<TaskIdActivity> abandonedOld =
                Robolectric.buildActivity(TaskIdActivity.class).setup();
        requestMockSelector(abandonedOld.get(), 0);
        mSubject.notifyActivityRecreating(abandonedOld.get());
        abandonedOld.pause().stop().destroy();
        verify(observer, never()).onAllWindowsDestroyed();

        TaskIdActivity.sNextTaskId = 20;
        ActivityController<TaskIdActivity> differentTaskFinishing =
                Robolectric.buildActivity(TaskIdActivity.class).setup();
        differentTaskFinishing.get().finish();
        differentTaskFinishing.pause().stop().destroy();
        verify(observer, never()).onAllWindowsDestroyed();

        ActivityController<OtherActivity> unrelatedFinishing =
                Robolectric.buildActivity(OtherActivity.class).setup();
        unrelatedFinishing.get().finish();
        unrelatedFinishing.pause().stop().destroy();
        verify(observer, never()).onAllWindowsDestroyed();

        TaskIdActivity.sNextTaskId = 10;
        ActivityController<TaskIdActivity> abandonedReplacement =
                Robolectric.buildActivity(TaskIdActivity.class).setup();
        abandonedReplacement.get().finish();
        abandonedReplacement.pause().stop().destroy();
        verify(observer, times(1)).onAllWindowsDestroyed();

        ShadowLooper.idleMainLooper(
                TabWindowManagerImpl.RECREATION_GRACE_PERIOD_MS, TimeUnit.MILLISECONDS);
        verify(observer, times(1)).onAllWindowsDestroyed();

        // TabWindowManagerImpl.destroy() also fires onAllWindowsDestroyed() so observers clean up.
        clearInvocations(observer);
        ActivityController<Activity> activityController2 = createActivity();
        requestMockSelector(activityController2.get(), 0);
        mSubject.destroy();
        verify(observer, times(1)).onAllWindowsDestroyed();
        destroyActivity(activityController2);
    }

    @Test
    public void testArchivedTeardownSnapshot_GuardsCleanupAndIgnoresNonOwner() {
        MockTabModelSelector archivedSelector = setupRecreateSubject();
        ActivityController<Activity> activityController = createActivity();
        MockTabModelSelector regularSelector = requestMockSelector(activityController.get(), 0);
        mSubject.keepAllTabModelsLoaded(Set.of(0), mProfile);
        regularSelector.markTabStateInitialized();

        assertNull(mSubject.getArchivedTabIdSnapshot());

        // Non-owner destruction notification is a no-op: keeps live selector and installs no
        // snapshot.
        MockTabModelSelector staleOtherSelector =
                new MockTabModelSelector(
                        mProfile, mIncognitoProfile, 0, 0, null, TabModelType.ARCHIVED);
        mSubject.onArchivedTabModelSelectorDestroyed(staleOtherSelector, Set.of(42));
        assertSame(archivedSelector, mSubject.getArchivedTabModelSelector());
        assertNull(mSubject.getArchivedTabIdSnapshot());

        // Owner destruction installs snapshot and nulls the archived selector.
        mSubject.onArchivedTabModelSelectorDestroyed(archivedSelector, Set.of(101));
        assertNull(mSubject.getArchivedTabModelSelector());
        assertEquals(Set.of(101), mSubject.getArchivedTabIdSnapshot());
        assertTrue(mSubject.isCleanupReady());

        var snapshotAllowedWatcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                "Tabs.ArchivedTabCleanupGate",
                                TabWindowManagerImpl.ArchivedTabCleanupGate.SNAPSHOT)
                        .expectBooleanRecord("Tabs.TabStateCleanupAbortedByArchive2", false)
                        .build();
        assertTrue(mSubject.canTabStateBeDeleted(999, /* isIncognito= */ false));
        snapshotAllowedWatcher.assertExpected();

        var snapshotBlockedWatcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecordTimes(
                                "Tabs.ArchivedTabCleanupGate",
                                TabWindowManagerImpl.ArchivedTabCleanupGate.SNAPSHOT,
                                2)
                        .expectBooleanRecord("Tabs.TabStateCleanupAbortedByArchive2", false)
                        .expectBooleanRecord("Tabs.TabThumbnailCleanupAbortedByArchive2", false)
                        .build();
        assertFalse(mSubject.canTabStateBeDeleted(101, /* isIncognito= */ false));
        assertFalse(mSubject.canTabThumbnailBeDeleted(101));
        snapshotBlockedWatcher.assertExpected();

        destroyActivity(activityController);
    }

    @Test
    public void testArchivedTeardownSnapshot_ClearsOnUninitializedReinitAndAllWindowsDestroyed() {
        MockTabModelSelector archivedSelector = setupRecreateSubject();
        ActivityController<Activity> activityController = createActivity();
        MockTabModelSelector regularSelector = requestMockSelector(activityController.get(), 0);
        mSubject.keepAllTabModelsLoaded(Set.of(0), mProfile);
        regularSelector.markTabStateInitialized();

        mSubject.onArchivedTabModelSelectorDestroyed(archivedSelector, Set.of(101));
        assertEquals(Set.of(101), mSubject.getArchivedTabIdSnapshot());

        // Re-attaching an uninitialized selector clears the snapshot and blocks cleanup until
        // initialization completes.
        MockTabModelSelector uninitSelector =
                new MockTabModelSelector(
                        mProfile, mIncognitoProfile, 0, 0, null, TabModelType.ARCHIVED);
        mSubject.setArchivedTabModelSelector(uninitSelector);
        assertNull(mSubject.getArchivedTabIdSnapshot());
        assertFalse(mSubject.isCleanupReady());

        var unknownWatcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                "Tabs.ArchivedTabCleanupGate",
                                TabWindowManagerImpl.ArchivedTabCleanupGate.UNKNOWN_ABORTED)
                        .expectBooleanRecord("Tabs.TabStateCleanupAbortedByArchive2", true)
                        .build();
        assertFalse(mSubject.canTabStateBeDeleted(999, /* isIncognito= */ false));
        unknownWatcher.assertExpected();

        uninitSelector.markTabStateInitialized();
        assertNull(mSubject.getArchivedTabIdSnapshot());
        var liveWatcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                "Tabs.ArchivedTabCleanupGate",
                                TabWindowManagerImpl.ArchivedTabCleanupGate.LIVE_SELECTOR)
                        .expectBooleanRecord("Tabs.TabStateCleanupAbortedByArchive2", false)
                        .build();
        assertTrue(mSubject.canTabStateBeDeleted(999, /* isIncognito= */ false));
        liveWatcher.assertExpected();

        // Teardown snapshot is cleared when all windows are destroyed.
        mSubject.onArchivedTabModelSelectorDestroyed(uninitSelector, Set.of(202));
        assertEquals(Set.of(202), mSubject.getArchivedTabIdSnapshot());
        destroyActivity(activityController);
        assertNull(mSubject.getArchivedTabIdSnapshot());
        var postResetWatcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                "Tabs.ArchivedTabCleanupGate",
                                TabWindowManagerImpl.ArchivedTabCleanupGate.UNKNOWN_ABORTED)
                        .expectBooleanRecord("Tabs.TabStateCleanupAbortedByArchive2", true)
                        .build();
        assertFalse(mSubject.canTabStateBeDeleted(999, /* isIncognito= */ false));
        postResetWatcher.assertExpected();
    }

    @Test
    public void testWarmRelaunch_WithArchivedSnapshot_MarksAllTabStateInitialized() {
        MockTabModelSelector archivedSelector = setupRecreateSubject();
        ActivityController<OtherActivity> unrelatedController =
                Robolectric.buildActivity(OtherActivity.class).setup();
        ActivityController<Activity> activityController0 = createActivity();
        MockTabModelSelector selector0 = requestMockSelector(activityController0.get(), 0);
        mSubject.keepAllTabModelsLoaded(Set.of(0), mProfile);
        selector0.markTabStateInitialized();
        assertTrue(mSubject.isAllTabStateInitialized());

        // Teardown archived selector with snapshot, then destroy the tabbed activity while an
        // unrelated activity remains alive so resetLoadedTabModelsState(false) preserves the
        // snapshot while resetting mAllTabState to UNINITIALIZED.
        mSubject.onArchivedTabModelSelectorDestroyed(archivedSelector, Set.of(101));
        destroyActivity(activityController0);
        assertFalse(mSubject.isAllTabStateInitialized());
        assertEquals(Set.of(101), mSubject.getArchivedTabIdSnapshot());

        // Warm relaunch without re-attaching an archived selector transitions UNINITIALIZED ->
        // INITIALIZED once the relaunched tabbed selector initializes.
        ActivityController<Activity> relaunchController = createActivity();
        MockTabModelSelector relaunchSelector = requestMockSelector(relaunchController.get(), 0);
        mSubject.keepAllTabModelsLoaded(Set.of(0), mProfile);
        relaunchSelector.markTabStateInitialized();
        assertTrue(mSubject.isAllTabStateInitialized());

        destroyActivity(relaunchController);
        unrelatedController.pause().stop().destroy();
    }

    @Test
    public void testCanTabStateBeDeleted_IncognitoExempt_ThumbnailsStillProtected() {
        ActivityController<Activity> activityController = createActivity();
        MockTabModelSelector regularSelector = requestMockSelector(activityController.get(), 0);
        regularSelector.markTabStateInitialized();

        // Unknown archive state: incognito tab state is deletable without recording
        // TabStateCleanupAbortedByArchive2, whereas thumbnail for the same ID is aborted.
        var incognitoWatcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                "Tabs.ArchivedTabCleanupGate",
                                TabWindowManagerImpl.ArchivedTabCleanupGate.INCOGNITO_EXEMPT)
                        .expectNoRecords("Tabs.TabStateCleanupAbortedByArchive2")
                        .build();
        assertTrue(mSubject.canTabStateBeDeleted(555, /* isIncognito= */ true));
        incognitoWatcher.assertExpected();

        var thumbnailUnknownWatcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                "Tabs.ArchivedTabCleanupGate",
                                TabWindowManagerImpl.ArchivedTabCleanupGate.UNKNOWN_ABORTED)
                        .expectBooleanRecord("Tabs.TabThumbnailCleanupAbortedByArchive2", true)
                        .build();
        assertFalse(mSubject.canTabThumbnailBeDeleted(555));
        thumbnailUnknownWatcher.assertExpected();

        // Even when a teardown snapshot contains ID 555, incognito state is deletable while the
        // shared thumbnail remains protected.
        MockTabModelSelector archivedSelector =
                new MockTabModelSelector(
                        mProfile, mIncognitoProfile, 0, 0, null, TabModelType.ARCHIVED);
        mSubject.setArchivedTabModelSelector(archivedSelector);
        mSubject.onArchivedTabModelSelectorDestroyed(archivedSelector, Set.of(555));
        assertTrue(mSubject.canTabStateBeDeleted(555, /* isIncognito= */ true));
        assertFalse(mSubject.canTabThumbnailBeDeleted(555));

        destroyActivity(activityController);
    }

    private static class TaskIdActivity extends Activity {
        static int sNextTaskId;
        private final int mTaskId = sNextTaskId;

        @Override
        public int getTaskId() {
            return mTaskId;
        }
    }

    private static class OtherActivity extends Activity {
        @Override
        public int getTaskId() {
            return 10;
        }
    }
}
