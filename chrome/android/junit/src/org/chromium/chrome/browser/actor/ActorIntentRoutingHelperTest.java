// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.actor;

import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyBoolean;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.doAnswer;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.InOrder;
import org.mockito.Mock;
import org.mockito.Mockito;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.Robolectric;
import org.robolectric.shadows.ShadowLooper;

import org.chromium.base.Callback;
import org.chromium.base.lifetime.Destroyable;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.OneshotSupplierImpl;
import org.chromium.base.supplier.SettableNonNullObservableSupplier;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.chrome.browser.actor.foreground_service.ActorForegroundServiceController.ActorRoutingSource;
import org.chromium.chrome.browser.app.tabmodel.ArchivedTabModelOrchestrator;
import org.chromium.chrome.browser.app.tabmodel.ArchivedTabModelOrchestrator.LeaseReason;
import org.chromium.chrome.browser.glic.GlicKeyedService;
import org.chromium.chrome.browser.glic.GlicKeyedService.GlicInvocationSource;
import org.chromium.chrome.browser.glic.GlicKeyedServiceFactory;
import org.chromium.chrome.browser.layouts.LayoutManager;
import org.chromium.chrome.browser.layouts.LayoutType;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileProvider;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabArchiveSettings;
import org.chromium.chrome.browser.tab.TabArchiver;
import org.chromium.chrome.browser.tab.TabLaunchType;
import org.chromium.chrome.browser.tabmodel.TabCreator;
import org.chromium.chrome.browser.tabmodel.TabList;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;
import org.chromium.chrome.browser.url_constants.UrlConstantResolver;
import org.chromium.chrome.browser.url_constants.UrlConstantResolverFactory;
import org.chromium.components.embedder_support.util.UrlConstants;

import java.util.Collections;
import java.util.concurrent.atomic.AtomicBoolean;

/** Unit tests for {@link ActorIntentRoutingHelper}. */
@RunWith(BaseRobolectricTestRunner.class)
public class ActorIntentRoutingHelperTest {
    private static final int TAB_ID = 42;
    private static final String CONVERSATION_ID = "conv-123";
    private static final String CUSTOM_NTP_URL = "https://custom-ntp.example/";

    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private TabModelSelector mTabModelSelector;
    @Mock private TabModel mRegularTabModel;
    @Mock private TabModel mArchivedTabModel;
    @Mock private LayoutManager mLayoutManager;
    @Mock private ProfileProvider mProfileProvider;
    @Mock private Profile mProfile;
    @Mock private TabCreator mRegularTabCreator;
    @Mock private GlicKeyedService mGlicKeyedService;
    @Mock private TabArchiveSettings mTabArchiveSettings;
    @Mock private ArchivedTabModelOrchestrator mArchivedOrchestrator;
    @Mock private Destroyable mLease;
    @Mock private TabArchiver mTabArchiver;
    @Mock private UrlConstantResolver mUrlConstantResolver;
    @Mock private Tab mTab;
    @Mock private Tab mArchivedTab;
    @Mock private Runnable mFallbackRunnable;
    @Mock private Callback<Boolean> mOnRescueFinished;

    private TestAsyncInitializationActivity mActivity;
    private OneshotSupplierImpl<ProfileProvider> mProfileProviderSupplier;
    private SettableNonNullObservableSupplier<Integer> mArchivedTabCountSupplier;
    private boolean mIsFinishingOrDestroyed;

    @Before
    public void setUp() {
        mActivity = Robolectric.buildActivity(TestAsyncInitializationActivity.class).get();
        mProfileProviderSupplier = new OneshotSupplierImpl<>();
        mProfileProviderSupplier.set(mProfileProvider);
        mArchivedTabCountSupplier = ObservableSuppliers.createNonNull(1);

        when(mProfileProvider.getOriginalProfile()).thenReturn(mProfile);
        when(mTabModelSelector.getModel(false)).thenReturn(mRegularTabModel);
        when(mTabModelSelector.getModels()).thenReturn(Collections.singletonList(mRegularTabModel));
        when(mTabModelSelector.getCurrentTabModelSupplier())
                .thenReturn(ObservableSuppliers.createMonotonic(mRegularTabModel));
        when(mTabModelSelector.isTabStateInitialized()).thenReturn(true);
        when(mRegularTabModel.getProfile()).thenReturn(mProfile);
        when(mRegularTabModel.index()).thenReturn(TabList.INVALID_TAB_INDEX);
        when(mTab.getId()).thenReturn(TAB_ID);
        when(mArchivedTab.getId()).thenReturn(TAB_ID);

        when(mTabArchiveSettings.getArchivedTabCountSupplier())
                .thenReturn(mArchivedTabCountSupplier);
        when(mArchivedOrchestrator.areTabModelsInitialized()).thenReturn(true);
        when(mArchivedOrchestrator.acquireLease(LeaseReason.RESCUE_ARCHIVED_TABS))
                .thenReturn(mLease);
        when(mArchivedOrchestrator.getTabModel()).thenReturn(mArchivedTabModel);
        when(mArchivedOrchestrator.getTabArchiver()).thenReturn(mTabArchiver);
        doAnswer(
                        invocation -> {
                            invocation.<Runnable>getArgument(0).run();
                            return null;
                        })
                .when(mArchivedOrchestrator)
                .runOnTabStateInitialized(any());

        when(mUrlConstantResolver.getNtpUrl()).thenReturn(CUSTOM_NTP_URL);

        GlicKeyedServiceFactory.setForTesting(mGlicKeyedService);
        TabArchiveSettings.setInstanceForTesting(mTabArchiveSettings);
        ArchivedTabModelOrchestrator.setInstanceForTesting(mArchivedOrchestrator);
        UrlConstantResolverFactory.setForTesting(mUrlConstantResolver);
    }

    @After
    public void tearDown() {
        GlicKeyedServiceFactory.setForTesting(null);
        TabArchiveSettings.setInstanceForTesting(null);
        ArchivedTabModelOrchestrator.setInstanceForTesting(null);
        UrlConstantResolverFactory.setForTesting(null);
    }

    @Test
    public void testCoordinateActorTabSelectionAndRescue_ExistingTab_InvokesGlic() {
        when(mTabModelSelector.getTabById(TAB_ID)).thenReturn(mTab);

        ActorIntentRoutingHelper.coordinateActorTabSelectionAndRescue(
                mActivity,
                () -> mIsFinishingOrDestroyed,
                mTabModelSelector,
                mLayoutManager,
                mProfileProviderSupplier,
                mProfile,
                TAB_ID,
                CONVERSATION_ID,
                ActorRoutingSource.NOTIFICATION,
                mRegularTabCreator,
                mFallbackRunnable);

        verify(mGlicKeyedService)
                .invokeWithConversation(mTab, CONVERSATION_ID, GlicInvocationSource.TOOLBAR_BUTTON);
        verify(mArchivedOrchestrator, never()).acquireLease(anyInt());
        verify(mFallbackRunnable, never()).run();
    }

    @Test
    public void testCoordinateActorTabSelectionAndRescue_RescuesArchivedTabAndInvokesGlic() {
        when(mArchivedTabModel.getTabById(TAB_ID)).thenReturn(mArchivedTab);
        doAnswer(
                        invocation -> {
                            when(mTabModelSelector.getTabById(TAB_ID)).thenReturn(mTab);
                            return null;
                        })
                .when(mTabArchiver)
                .unarchiveAndRestoreTabs(
                        eq(mRegularTabCreator),
                        eq(Collections.singletonList(mArchivedTab)),
                        eq(true),
                        eq(true));

        ActorIntentRoutingHelper.coordinateActorTabSelectionAndRescue(
                mActivity,
                () -> mIsFinishingOrDestroyed,
                mTabModelSelector,
                mLayoutManager,
                mProfileProviderSupplier,
                mProfile,
                TAB_ID,
                CONVERSATION_ID,
                ActorRoutingSource.NOTIFICATION,
                mRegularTabCreator,
                mFallbackRunnable);
        ShadowLooper.runUiThreadTasks();

        verify(mTabArchiver)
                .unarchiveAndRestoreTabs(
                        mRegularTabCreator, Collections.singletonList(mArchivedTab), true, true);
        verify(mLease).destroy();
        verify(mGlicKeyedService)
                .invokeWithConversation(mTab, CONVERSATION_ID, GlicInvocationSource.TOOLBAR_BUTTON);
        verify(mFallbackRunnable, never()).run();
    }

    @Test
    public void testCoordinateActorTabSelectionAndRescue_NotFound_RunsFallbackRunnable() {
        mArchivedTabCountSupplier.set(0);

        ActorIntentRoutingHelper.coordinateActorTabSelectionAndRescue(
                mActivity,
                () -> mIsFinishingOrDestroyed,
                mTabModelSelector,
                mLayoutManager,
                mProfileProviderSupplier,
                mProfile,
                TAB_ID,
                CONVERSATION_ID,
                ActorRoutingSource.NOTIFICATION,
                mRegularTabCreator,
                mFallbackRunnable);
        ShadowLooper.runUiThreadTasks();

        verify(mFallbackRunnable).run();
        verify(mGlicKeyedService, never()).invokeWithConversation(any(), any(), anyInt());
    }

    @Test
    public void testCoordinateActorTabSelectionAndRescue_ActivityFinishing_SkipsCallbacks() {
        mIsFinishingOrDestroyed = true;
        when(mTabModelSelector.getTabById(TAB_ID)).thenReturn(mTab);

        ActorIntentRoutingHelper.coordinateActorTabSelectionAndRescue(
                mActivity,
                () -> mIsFinishingOrDestroyed,
                mTabModelSelector,
                mLayoutManager,
                mProfileProviderSupplier,
                mProfile,
                TAB_ID,
                CONVERSATION_ID,
                ActorRoutingSource.NOTIFICATION,
                mRegularTabCreator,
                mFallbackRunnable);

        verify(mGlicKeyedService, never()).invokeWithConversation(any(), any(), anyInt());
        verify(mArchivedOrchestrator, never()).acquireLease(anyInt());
        verify(mFallbackRunnable, never()).run();
    }

    @Test
    public void testSelectFallbackRegularTabAndInvokeGlic_UsesCurrentRegularTab() {
        when(mRegularTabModel.index()).thenReturn(0);
        when(mRegularTabModel.getTabAt(0)).thenReturn(mTab);

        ActorIntentRoutingHelper.selectFallbackRegularTabAndInvokeGlic(
                mActivity,
                mTabModelSelector,
                mLayoutManager,
                mProfileProviderSupplier,
                mRegularTabCreator,
                CONVERSATION_ID);

        verify(mTabModelSelector).selectModel(false);
        verify(mRegularTabCreator, never()).launchUrl(any(), anyInt());
        verify(mGlicKeyedService)
                .invokeWithConversation(mTab, CONVERSATION_ID, GlicInvocationSource.TOOLBAR_BUTTON);
    }

    @Test
    public void testSelectFallbackRegularTabAndInvokeGlic_CurrentTabClosing_SelectsNextUsableTab() {
        Tab usableTab = mock(Tab.class);
        when(mTab.isClosing()).thenReturn(true);
        when(mRegularTabModel.index()).thenReturn(0);
        when(mRegularTabModel.getCount()).thenReturn(2);
        when(mRegularTabModel.getTabAt(0)).thenReturn(mTab);
        when(mRegularTabModel.getTabAt(1)).thenReturn(usableTab);

        ActorIntentRoutingHelper.selectFallbackRegularTabAndInvokeGlic(
                mActivity,
                mTabModelSelector,
                mLayoutManager,
                mProfileProviderSupplier,
                mRegularTabCreator,
                CONVERSATION_ID);

        verify(mRegularTabModel).setIndex(eq(1), anyInt());
        verify(mRegularTabCreator, never()).launchUrl(any(), anyInt());
        verify(mGlicKeyedService)
                .invokeWithConversation(
                        usableTab, CONVERSATION_ID, GlicInvocationSource.TOOLBAR_BUTTON);
    }

    @Test
    public void testSelectFallbackRegularTabAndInvokeGlic_NoUsableTab_CreatesSingleNtp() {
        when(mRegularTabCreator.launchUrl(CUSTOM_NTP_URL, TabLaunchType.FROM_CHROME_UI))
                .thenReturn(mTab);

        ActorIntentRoutingHelper.selectFallbackRegularTabAndInvokeGlic(
                mActivity,
                mTabModelSelector,
                mLayoutManager,
                mProfileProviderSupplier,
                mRegularTabCreator,
                CONVERSATION_ID);

        InOrder inOrder = Mockito.inOrder(mRegularTabCreator, mTabModelSelector);
        inOrder.verify(mRegularTabCreator).launchUrl(CUSTOM_NTP_URL, TabLaunchType.FROM_CHROME_UI);
        inOrder.verify(mTabModelSelector).selectModel(false);
        verify(mGlicKeyedService)
                .invokeWithConversation(mTab, CONVERSATION_ID, GlicInvocationSource.TOOLBAR_BUTTON);
    }

    @Test
    public void testSelectFallbackRegularTabAndInvokeGlic_NullProfile_UsesDefaultNtpUrl() {
        when(mRegularTabModel.getProfile()).thenReturn(null);
        when(mRegularTabCreator.launchUrl(UrlConstants.NTP_URL, TabLaunchType.FROM_CHROME_UI))
                .thenReturn(mTab);

        ActorIntentRoutingHelper.selectFallbackRegularTabAndInvokeGlic(
                mActivity,
                mTabModelSelector,
                mLayoutManager,
                mProfileProviderSupplier,
                mRegularTabCreator,
                CONVERSATION_ID);

        verify(mRegularTabCreator).launchUrl(UrlConstants.NTP_URL, TabLaunchType.FROM_CHROME_UI);
        verify(mGlicKeyedService)
                .invokeWithConversation(mTab, CONVERSATION_ID, GlicInvocationSource.TOOLBAR_BUTTON);
    }

    @Test
    public void
            testSelectFallbackRegularTabAndInvokeGlic_HubVisible_SwitchesToBrowsingAfterSelectModel() {
        when(mRegularTabModel.index()).thenReturn(0);
        when(mRegularTabModel.getTabAt(0)).thenReturn(mTab);
        when(mLayoutManager.isLayoutVisible(LayoutType.HUB)).thenReturn(true);

        ActorIntentRoutingHelper.selectFallbackRegularTabAndInvokeGlic(
                mActivity,
                mTabModelSelector,
                mLayoutManager,
                mProfileProviderSupplier,
                mRegularTabCreator,
                CONVERSATION_ID);

        InOrder inOrder = Mockito.inOrder(mTabModelSelector, mLayoutManager);
        inOrder.verify(mTabModelSelector).selectModel(false);
        inOrder.verify(mLayoutManager).showLayout(LayoutType.BROWSING, false);
    }

    @Test
    public void testSelectFallbackRegularTabAndInvokeGlic_HubNotVisible_DoesNotSwitchLayout() {
        when(mRegularTabModel.index()).thenReturn(0);
        when(mRegularTabModel.getTabAt(0)).thenReturn(mTab);
        when(mLayoutManager.isLayoutVisible(LayoutType.HUB)).thenReturn(false);

        ActorIntentRoutingHelper.selectFallbackRegularTabAndInvokeGlic(
                mActivity,
                mTabModelSelector,
                mLayoutManager,
                mProfileProviderSupplier,
                mRegularTabCreator,
                CONVERSATION_ID);

        verify(mLayoutManager, never()).showLayout(anyInt(), anyBoolean());
    }

    @Test
    public void testMaybeRescueArchivedTab_OffTheRecordProfile_ReturnsFalse() {
        when(mProfile.isOffTheRecord()).thenReturn(true);

        ActorIntentRoutingHelper.maybeRescueArchivedTab(
                () -> mIsFinishingOrDestroyed,
                mTabModelSelector,
                mRegularTabCreator,
                mProfile,
                TAB_ID,
                mOnRescueFinished);

        verify(mOnRescueFinished).onResult(false);
        verify(mArchivedOrchestrator, never()).acquireLease(anyInt());
    }

    @Test
    public void testMaybeRescueArchivedTab_TabInRegularModel_ReturnsFalse() {
        when(mRegularTabModel.getTabById(TAB_ID)).thenReturn(mTab);

        ActorIntentRoutingHelper.maybeRescueArchivedTab(
                () -> mIsFinishingOrDestroyed,
                mTabModelSelector,
                mRegularTabCreator,
                mProfile,
                TAB_ID,
                mOnRescueFinished);

        verify(mOnRescueFinished).onResult(false);
        verify(mArchivedOrchestrator, never()).acquireLease(anyInt());
    }

    @Test
    public void testMaybeRescueArchivedTab_NoArchivedTabs_ReturnsFalse() {
        mArchivedTabCountSupplier.set(0);

        ActorIntentRoutingHelper.maybeRescueArchivedTab(
                () -> mIsFinishingOrDestroyed,
                mTabModelSelector,
                mRegularTabCreator,
                mProfile,
                TAB_ID,
                mOnRescueFinished);

        verify(mOnRescueFinished).onResult(false);
        verify(mArchivedOrchestrator, never()).acquireLease(anyInt());
    }

    @Test
    public void testMaybeRescueArchivedTab_NullLease_ReturnsFalse() {
        when(mArchivedOrchestrator.acquireLease(LeaseReason.RESCUE_ARCHIVED_TABS)).thenReturn(null);

        ActorIntentRoutingHelper.maybeRescueArchivedTab(
                () -> mIsFinishingOrDestroyed,
                mTabModelSelector,
                mRegularTabCreator,
                mProfile,
                TAB_ID,
                mOnRescueFinished);

        verify(mOnRescueFinished).onResult(false);
        verify(mArchivedOrchestrator, never()).runOnTabStateInitialized(any());
    }

    @Test
    public void testMaybeRescueArchivedTab_ActivityDestroyed_DestroysLeaseAndSkipsCallback() {
        when(mArchivedTabModel.getTabById(TAB_ID)).thenReturn(mArchivedTab);
        AtomicBoolean finishing = new AtomicBoolean(false);
        doAnswer(
                        invocation -> {
                            finishing.set(true);
                            invocation.<Runnable>getArgument(0).run();
                            return null;
                        })
                .when(mArchivedOrchestrator)
                .runOnTabStateInitialized(any());

        ActorIntentRoutingHelper.maybeRescueArchivedTab(
                finishing::get,
                mTabModelSelector,
                mRegularTabCreator,
                mProfile,
                TAB_ID,
                mOnRescueFinished);
        ShadowLooper.runUiThreadTasks();

        verify(mLease).destroy();
        verify(mTabArchiver, never())
                .unarchiveAndRestoreTabs(any(), any(), anyBoolean(), anyBoolean());
        verify(mOnRescueFinished, never()).onResult(any());
    }

    @Test
    public void testMaybeRescueArchivedTab_ArchivedTabMissing_DestroysLeaseAndReturnsFalse() {
        ActorIntentRoutingHelper.maybeRescueArchivedTab(
                () -> mIsFinishingOrDestroyed,
                mTabModelSelector,
                mRegularTabCreator,
                mProfile,
                TAB_ID,
                mOnRescueFinished);
        ShadowLooper.runUiThreadTasks();

        verify(mLease).destroy();
        verify(mTabArchiver, never())
                .unarchiveAndRestoreTabs(any(), any(), anyBoolean(), anyBoolean());
        verify(mOnRescueFinished).onResult(false);
    }

    @Test
    public void testMaybeRescueArchivedTab_Success_UnarchivesAndDestroysLease() {
        when(mArchivedTabModel.getTabById(TAB_ID)).thenReturn(mArchivedTab);

        ActorIntentRoutingHelper.maybeRescueArchivedTab(
                () -> mIsFinishingOrDestroyed,
                mTabModelSelector,
                mRegularTabCreator,
                mProfile,
                TAB_ID,
                mOnRescueFinished);
        ShadowLooper.runUiThreadTasks();

        verify(mTabArchiver)
                .unarchiveAndRestoreTabs(
                        mRegularTabCreator, Collections.singletonList(mArchivedTab), true, true);
        verify(mLease).destroy();
        verify(mOnRescueFinished).onResult(true);
    }
}
