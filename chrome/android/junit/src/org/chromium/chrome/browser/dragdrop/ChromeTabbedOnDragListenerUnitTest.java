// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.dragdrop;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.Mockito.atLeastOnce;
import static org.mockito.Mockito.clearInvocations;
import static org.mockito.Mockito.doReturn;
import static org.mockito.Mockito.lenient;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import android.app.Activity;
import android.content.ClipDescription;
import android.content.Context;
import android.view.DragEvent;
import android.view.View;
import android.widget.TextView;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.Mockito;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;
import org.robolectric.Robolectric;
import org.robolectric.annotation.Config;
import org.robolectric.shadows.ShadowToast;

import org.chromium.base.supplier.OneshotSupplierImpl;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.base.test.util.UserActionTester;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.incognito.IncognitoUtils;
import org.chromium.chrome.browser.layouts.LayoutStateProvider;
import org.chromium.chrome.browser.layouts.LayoutType;
import org.chromium.chrome.browser.multiwindow.MultiInstanceManager;
import org.chromium.chrome.browser.multiwindow.MultiInstanceOrchestrator;
import org.chromium.chrome.browser.multiwindow.MultiInstanceOrchestratorFactory;
import org.chromium.chrome.browser.ntp.NewTabPage;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tabmodel.TabGroupMetadata;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;
import org.chromium.components.tab_groups.TabGroupId;
import org.chromium.ui.dragdrop.DragDropGlobalState;
import org.chromium.ui.dragdrop.DragDropMetricUtils.DragDropResult;
import org.chromium.ui.dragdrop.DragDropMetricUtils.DragDropType;

import java.util.ArrayList;
import java.util.Collections;

@RunWith(BaseRobolectricTestRunner.class)
public class ChromeTabbedOnDragListenerUnitTest {
    private static final int SOURCE_INSTANCE_ID = 1;

    @Rule
    public final MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Mock private MultiInstanceManager mMultiInstanceManager;
    @Mock private TabModelSelector mTabModelSelector;
    @Mock private TabModel mTabModel;
    @Mock private TabModel mIncognitoTabModel;
    @Mock private Tab mTab;
    @Mock private Tab mCurrentTab;
    @Mock private NewTabPage mOriginalNtp;
    @Mock private NewTabPage mCurrentNtp;
    @Mock private LayoutStateProvider mLayoutStateProvider;
    @Mock private DragDropGlobalState mDragDropGlobalState;
    @Mock private TabGroupMetadata mTabGroupMetadata;
    @Mock private MultiInstanceOrchestrator mMultiInstanceOrchestrator;

    private OneshotSupplierImpl<LayoutStateProvider> mLayoutStateProviderSupplierImpl;
    private final ClipDescription mTabClipDescription =
            new ClipDescription(null, new String[] {"chrome/tab"});
    private final ClipDescription mTabGroupClipDescription =
            new ClipDescription(null, new String[] {"chrome/tab-group"});
    private final ClipDescription mMultiTabClipDescription =
            new ClipDescription(null, new String[] {"chrome/multi-tab"});
    private Context mContext;
    private ChromeTabbedOnDragListener mChromeTabbedOnDragListener;
    private View mCompositorViewHolder;
    private UserActionTester mUserActionTest;

    @Before
    public void setup() {
        mContext = Robolectric.buildActivity(Activity.class).setup().get();
        mLayoutStateProviderSupplierImpl = new OneshotSupplierImpl<>();
        mLayoutStateProviderSupplierImpl.set(mLayoutStateProvider);
        MultiInstanceOrchestratorFactory.setInstanceForTesting(mMultiInstanceOrchestrator);
        mChromeTabbedOnDragListener =
                new ChromeTabbedOnDragListener(
                        mMultiInstanceManager,
                        mTabModelSelector,
                        mContext,
                        mLayoutStateProviderSupplierImpl);
        mCompositorViewHolder = new View(mContext);
        mUserActionTest = new UserActionTester();
        lenient().when(mTabModelSelector.getCurrentTab()).thenReturn(mCurrentTab);
        lenient().when(mTabModelSelector.getCurrentModel()).thenReturn(mTabModel);
        DragDropGlobalState.setInstanceForTesting(mDragDropGlobalState);
    }

    @Test
    public void testOnDrag_ActionDragStarted() {
        doTestOnDragActionDragStarted(/* isGroupDrag= */ false, /* isMultiTabDrag= */ false);
    }

    @Test
    public void testOnDrag_ActionDragStarted_TabGroup() {
        doTestOnDragActionDragStarted(/* isGroupDrag= */ true, /* isMultiTabDrag= */ false);
    }

    @Test
    public void testOnDrag_ActionDragStarted_MultiTab() {
        doTestOnDragActionDragStarted(/* isGroupDrag= */ false, /* isMultiTabDrag= */ true);
    }

    @Test
    public void testOnDrag_ActionDragStarted_NullSelectedTab() {
        when(mTabModelSelector.getCurrentTab()).thenReturn(null);
        assertTrue(
                "Drag started should return true even when selected tab is null.",
                mChromeTabbedOnDragListener.onDrag(
                        mCompositorViewHolder,
                        mockDragEvent(
                                DragEvent.ACTION_DRAG_STARTED,
                                /* isGroupDrag= */ false,
                                /* isMultiTabDrag= */ false)));
    }

    private void doTestOnDragActionDragStarted(boolean isGroupDrag, boolean isMultiTabDrag) {
        // Drag started should return false, since drag source is not chrome tab or group.
        assertFalse(
                "Drag started should return false.",
                mChromeTabbedOnDragListener.onDrag(
                        mCompositorViewHolder,
                        mockDragEvent(
                                DragEvent.ACTION_DRAG_STARTED,
                                new ClipDescription(null, new String[] {"/image*"}))));
        assertTrue(
                "Drag started should return true.",
                mChromeTabbedOnDragListener.onDrag(
                        mCompositorViewHolder,
                        mockDragEvent(DragEvent.ACTION_DRAG_STARTED, isGroupDrag, isMultiTabDrag)));
    }

    @Test
    public void testOnDrag_ActionDragStarted_GlobalStateNotSet() {
        // Drag started should return false, since dragged state is not set.
        DragDropGlobalState.clearForTesting();
        assertFalse(
                "Tab drag started should return false.",
                mChromeTabbedOnDragListener.onDrag(
                        mCompositorViewHolder,
                        mockDragEvent(
                                DragEvent.ACTION_DRAG_STARTED,
                                /* isGroupDrag= */ false,
                                /* isMultiTabDrag= */ false)));
        assertFalse(
                "Tab group drag started should return false.",
                mChromeTabbedOnDragListener.onDrag(
                        mCompositorViewHolder,
                        mockDragEvent(
                                DragEvent.ACTION_DRAG_STARTED,
                                /* isGroupDrag= */ true,
                                /* isMultiTabDrag= */ false)));
        assertFalse(
                "Multi-tab drag started should return false.",
                mChromeTabbedOnDragListener.onDrag(
                        mCompositorViewHolder,
                        mockDragEvent(
                                DragEvent.ACTION_DRAG_STARTED,
                                /* isGroupDrag= */ false,
                                /* isMultiTabDrag= */ true)));
    }

    @Test
    public void testOnDrag_ActionDrop_TabSwitcher() {
        doTestOnDragActionDropInTabSwitcher(/* isGroupDrag= */ false, /* isMultiTabDrag= */ false);
    }

    @Test
    public void testOnDrag_ActionDrop_TabSwitcher_TabGroup() {
        doTestOnDragActionDropInTabSwitcher(/* isGroupDrag= */ true, /* isMultiTabDrag= */ false);
    }

    @Test
    public void testOnDrag_ActionDrop_TabSwitcher_MultiTab() {
        doTestOnDragActionDropInTabSwitcher(/* isGroupDrag= */ false, /* isMultiTabDrag= */ true);
    }

    private void doTestOnDragActionDropInTabSwitcher(boolean isGroupDrag, boolean isMultiTabDrag) {
        String resultHistogram =
                String.format(
                        "Android.DragDrop.%s.FromStrip.Result",
                        getTabSelectionType(isGroupDrag, isMultiTabDrag));
        HistogramWatcher histogramExpectation =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(resultHistogram, DragDropResult.IGNORED_TAB_SWITCHER)
                        .expectNoRecords("Android.DragDrop.Tab.Type")
                        .expectNoRecords("Android.DragDrop.TabGroup.Type")
                        .build();
        // Call drag start to set states.
        assertTrue(
                "Drag started should return true.",
                mChromeTabbedOnDragListener.onDrag(
                        mCompositorViewHolder,
                        mockDragEvent(DragEvent.ACTION_DRAG_STARTED, isGroupDrag, isMultiTabDrag)));

        // Drop should return false, since it is trying to drop into tab switcher.
        when(mLayoutStateProvider.isLayoutVisible(LayoutType.HUB)).thenReturn(true);
        assertFalse(
                "Action drop should return false",
                mChromeTabbedOnDragListener.onDrag(
                        mCompositorViewHolder,
                        mockDragEvent(DragEvent.ACTION_DROP, isGroupDrag, isMultiTabDrag)));

        // Assert we do not notify that Chrome has handled the drop.
        assertFalse(
                "Should not notify that Chrome handled drop when false returned.",
                DragDropGlobalState.didChromeHandleDrop());

        // Verify histograms.
        histogramExpectation.assertExpected();
    }

    @Test
    public void testOnDrag_ActionDrop_SameInstance() {
        doTestOnDragActionDropInSameInstance(/* isGroupDrag= */ false, /* isMultiTabDrag= */ false);
    }

    @Test
    public void testOnDrag_ActionDrop_SameInstance_TabGroup() {
        doTestOnDragActionDropInSameInstance(/* isGroupDrag= */ true, /* isMultiTabDrag= */ false);
    }

    @Test
    public void testOnDrag_ActionDrop_SameInstance_MultiTab() {
        doTestOnDragActionDropInSameInstance(/* isGroupDrag= */ false, /* isMultiTabDrag= */ true);
    }

    private void doTestOnDragActionDropInSameInstance(boolean isGroupDrag, boolean isMultiTabDrag) {
        String resultHistogram =
                String.format(
                        "Android.DragDrop.%s.FromStrip.Result",
                        getTabSelectionType(isGroupDrag, isMultiTabDrag));
        HistogramWatcher histogramExpectation =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(resultHistogram, DragDropResult.IGNORED_SAME_INSTANCE)
                        .expectNoRecords("Android.DragDrop.Tab.Type")
                        .expectNoRecords("Android.DragDrop.TabGroup.Type")
                        .build();
        setGlobalStateData(isGroupDrag, isMultiTabDrag);
        when(mMultiInstanceManager.getCurrentInstanceId()).thenReturn(SOURCE_INSTANCE_ID);
        when(mDragDropGlobalState.isDragSourceInstance(SOURCE_INSTANCE_ID)).thenReturn(true);

        // Call drag start to set states.
        assertTrue(
                "Drag started should return true.",
                mChromeTabbedOnDragListener.onDrag(
                        mCompositorViewHolder,
                        mockDragEvent(DragEvent.ACTION_DRAG_STARTED, isGroupDrag, isMultiTabDrag)));

        // Drop should return false, since the destination instance is the same as the source
        // instance.
        when(mLayoutStateProvider.isLayoutVisible(LayoutType.HUB)).thenReturn(false);
        assertFalse(
                "Action drop should return false",
                mChromeTabbedOnDragListener.onDrag(
                        mCompositorViewHolder,
                        mockDragEvent(DragEvent.ACTION_DROP, isGroupDrag, isMultiTabDrag)));

        // Assert we do notify that Chrome has handled the drop.
        assertFalse(
                "Should not notify that Chrome handled drop when false returned.",
                DragDropGlobalState.didChromeHandleDrop());

        // Verify histograms.
        histogramExpectation.assertExpected();
    }

    @Test
    public void testOnDrag_ActionDrop_GlobalStateCleared() {
        doTestOnDragActionDropWithClearedGlobalState(
                /* isGroupDrag= */ false, /* isMultiTabDrag= */ false);
    }

    @Test
    public void testOnDrag_ActionDrop_GlobalStateCleared_TabGroup() {
        doTestOnDragActionDropWithClearedGlobalState(
                /* isGroupDrag= */ true, /* isMultiTabDrag= */ false);
    }

    @Test
    public void testOnDrag_ActionDrop_GlobalStateCleared_MultiTab() {
        doTestOnDragActionDropWithClearedGlobalState(
                /* isGroupDrag= */ false, /* isMultiTabDrag= */ true);
    }

    private void doTestOnDragActionDropWithClearedGlobalState(
            boolean isGroupDrag, boolean isMultiTabDrag) {
        String resultHistogram =
                String.format(
                        "Android.DragDrop.%s.FromStrip.Result",
                        getTabSelectionType(isGroupDrag, isMultiTabDrag));
        HistogramWatcher histogramExpectation =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(resultHistogram, DragDropResult.ERROR_CONTENT_NOT_FOUND)
                        .expectNoRecords("Android.DragDrop.Tab.Type")
                        .expectNoRecords("Android.DragDrop.TabGroup.Type")
                        .expectNoRecords("Android.DragDrop.MultiTab.Type")
                        .build();

        // Call drag start while the global state is still live.
        assertTrue(
                "Drag started should return true.",
                mChromeTabbedOnDragListener.onDrag(
                        mCompositorViewHolder,
                        mockDragEvent(DragEvent.ACTION_DRAG_STARTED, isGroupDrag, isMultiTabDrag)));

        // The source window tears down mid-drag and clears the process-wide state. This window
        // then receives a late drop, and must reject it rather than crash.
        DragDropGlobalState.clearForTesting();
        when(mLayoutStateProvider.isLayoutVisible(LayoutType.HUB)).thenReturn(false);

        assertFalse(
                "Action drop should return false when the global state has been cleared.",
                mChromeTabbedOnDragListener.onDrag(
                        mCompositorViewHolder,
                        mockDragEvent(DragEvent.ACTION_DROP, isGroupDrag, isMultiTabDrag)));

        mChromeTabbedOnDragListener.onDrag(
                mCompositorViewHolder,
                mockDragEvent(DragEvent.ACTION_DRAG_ENDED, isGroupDrag, isMultiTabDrag));

        // Verify histograms.
        histogramExpectation.assertExpected();
    }

    @Test
    public void testOnDrag_ActionDrop_Success() {
        // Setup drag drop global state.
        setGlobalStateData(/* isGroupDrag= */ false, /* isMultiTabDrag= */ false);

        // Verify action drop is success.
        verifyActionDropSuccess(/* isGroupDrag= */ false, /* isMultiTabDrag= */ false);

        // Verify user action `TabRemovedFromGroup` is not recorded.
        assertEquals(
                "TabRemovedFromGroup should not be recorded as the tab being dragged is not in a"
                        + " tab group",
                0,
                mUserActionTest.getActionCount("MobileToolbarReorderTab.TabRemovedFromGroup"));
    }

    @Test
    public void testOnDrag_ActionDrop_Success_RecordTabRemovedFromGroup() {
        // The tab being dragged is in a tab group.
        when(mDragDropGlobalState.getData())
                .thenReturn(
                        new ChromeTabDropDataAndroid.Builder()
                                .withTab(mTab)
                                .withTabInGroup(true)
                                .build());

        // Verify action drop is success.
        verifyActionDropSuccess(/* isGroupDrag= */ false, /* isMultiTabDrag= */ false);

        // Verify user action `TabRemovedFromGroup` is recorded.
        assertEquals(
                "TabRemovedFromGroup should be recorded",
                1,
                mUserActionTest.getActionCount("MobileToolbarReorderTab.TabRemovedFromGroup"));
    }

    @Test
    public void testOnDrag_ActionDrop_Success_TabGroup() {
        // Setup drag drop global state.
        setGlobalStateData(/* isGroupDrag= */ true, /* isMultiTabDrag= */ false);

        // Verify action drop is success.
        verifyActionDropSuccess(/* isGroupDrag= */ true, /* isMultiTabDrag= */ false);
    }

    @Test
    public void testOnDrag_ActionDrop_Success_MultiTab() {
        // Setup drag drop global state.
        setGlobalStateData(/* isGroupDrag= */ false, /* isMultiTabDrag= */ true);

        // Verify action drop is success.
        verifyActionDropSuccess(/* isGroupDrag= */ false, /* isMultiTabDrag= */ true);
    }

    @Test
    public void testOnDrag_ActionDrop_SameModel_NonIncognitoOtrTab() {
        setGlobalStateData(/* isGroupDrag= */ false, /* isMultiTabDrag= */ false);
        TabModel otrModel = Mockito.mock(TabModel.class);
        when(mCurrentTab.isOffTheRecord()).thenReturn(true);
        when(mTabModelSelector.getModel(true)).thenReturn(otrModel);
        when(otrModel.indexOf(mCurrentTab)).thenReturn(2);
        when(mMultiInstanceManager.getCurrentInstanceId()).thenReturn(2);
        when(mLayoutStateProvider.isLayoutVisible(LayoutType.HUB)).thenReturn(false);

        assertTrue(
                mChromeTabbedOnDragListener.onDrag(
                        mCompositorViewHolder,
                        mockDragEvent(
                                DragEvent.ACTION_DROP,
                                /* isGroupDrag= */ false,
                                /* isMultiTabDrag= */ false)));
        verify(mMultiInstanceOrchestrator)
                .moveTabsToWindowByIdChecked(
                        2, Collections.singletonList(mTab), 3, Tab.INVALID_TAB_ID, true);
    }

    @Test
    public void testOnDrag_ActionDrop_SameModel_NullCurrentTab() {
        setGlobalStateData(/* isGroupDrag= */ false, /* isMultiTabDrag= */ false);
        when(mTabModelSelector.getCurrentTab()).thenReturn(null);
        when(mMultiInstanceManager.getCurrentInstanceId()).thenReturn(2);
        when(mLayoutStateProvider.isLayoutVisible(LayoutType.HUB)).thenReturn(false);

        assertTrue(
                mChromeTabbedOnDragListener.onDrag(
                        mCompositorViewHolder,
                        mockDragEvent(
                                DragEvent.ACTION_DROP,
                                /* isGroupDrag= */ false,
                                /* isMultiTabDrag= */ false)));
        verify(mMultiInstanceOrchestrator)
                .moveTabsToWindowByIdChecked(
                        2, Collections.singletonList(mTab), 0, Tab.INVALID_TAB_ID, true);
    }

    @Test
    public void testOnDrag_ActionDrop_TabGroup_MhtmlTab_Blocked() {
        HistogramWatcher histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                "Android.DragDrop.TabGroup.FromStrip.Result",
                                DragDropResult.IGNORED_MHTML_TAB)
                        .expectNoRecords("Android.DragDrop.TabGroup.Type")
                        .build();
        String mhtmlTabTitle = "offline.mhtml";
        TabGroupMetadata mhtmlGroupMetadata =
                new TabGroupMetadata(
                        /* selectedTabId= */ 0,
                        /* sourceWindowId= */ SOURCE_INSTANCE_ID,
                        /* tabGroupId= */ TabGroupId.generateNew(),
                        /* tabIdsToUrls= */ new ArrayList<>(),
                        /* tabGroupColor= */ 0,
                        /* tabGroupTitle= */ "",
                        mhtmlTabTitle,
                        /* tabGroupCollapsed= */ false,
                        /* isIncognito= */ false);
        when(mDragDropGlobalState.getData())
                .thenReturn(
                        new ChromeTabGroupDropDataAndroid.Builder()
                                .withTabGroupMetadata(mhtmlGroupMetadata)
                                .withTabs(Collections.singletonList(mTab))
                                .build());
        when(mMultiInstanceManager.getCurrentInstanceId()).thenReturn(2);
        when(mLayoutStateProvider.isLayoutVisible(LayoutType.HUB)).thenReturn(false);
        assertFalse(
                mChromeTabbedOnDragListener.onDrag(
                        mCompositorViewHolder,
                        mockDragEvent(
                                DragEvent.ACTION_DROP,
                                /* isGroupDrag= */ true,
                                /* isMultiTabDrag= */ false)));
        assertFalse(DragDropGlobalState.didChromeHandleDrop());
        assertNotNull(ShadowToast.getLatestToast());
        TextView toastView = (TextView) ShadowToast.getLatestToast().getView();
        assertEquals(
                mContext.getString(R.string.tab_cannot_be_moved, mhtmlTabTitle),
                toastView.getText().toString());
        verify(mMultiInstanceOrchestrator, never())
                .moveTabGroupToWindowByIdChecked(
                        Mockito.anyInt(), Mockito.any(), Mockito.anyInt(), Mockito.anyBoolean());
        histogramWatcher.assertExpected();
    }

    private void verifyActionDropSuccess(boolean isGroupDrag, boolean isMultiTabDrag) {
        String histogram =
                String.format(
                        "Android.DragDrop.%s.Type",
                        getTabSelectionType(isGroupDrag, isMultiTabDrag));

        HistogramWatcher.Builder builder =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(histogram, DragDropType.TAB_STRIP_TO_CONTENT)
                        .expectNoRecords("Android.DragDrop.Tab.FromStrip.Result")
                        .expectNoRecords("Android.DragDrop.TabGroup.FromStrip.Result");
        HistogramWatcher histogramWatcher = builder.build();

        // Call drag start to set states.
        assertTrue(
                "Drag started should return true.",
                mChromeTabbedOnDragListener.onDrag(
                        mCompositorViewHolder,
                        mockDragEvent(DragEvent.ACTION_DRAG_STARTED, isGroupDrag, isMultiTabDrag)));

        // Drop should return true, since the destination instance is not the same as the source
        // instance.
        when(mMultiInstanceManager.getCurrentInstanceId()).thenReturn(2);
        when(mTabModelSelector.getModel(false)).thenReturn(mTabModel);
        when(mLayoutStateProvider.isLayoutVisible(LayoutType.HUB)).thenReturn(false);
        assertTrue(
                "Action drop should return true",
                mChromeTabbedOnDragListener.onDrag(
                        mCompositorViewHolder,
                        mockDragEvent(DragEvent.ACTION_DROP, isGroupDrag, isMultiTabDrag)));

        // Assert we do notify that Chrome has handled the drop.
        assertTrue(
                "Should notify that Chrome handled drop when true returned.",
                DragDropGlobalState.didChromeHandleDrop());

        histogramWatcher.assertExpected();
    }

    @Test
    public void testOnDrag_ActionDragEnded_ReenableSearchBox() {
        // Mock current tab is a NTP.
        when(mCurrentTab.getNativePage()).thenReturn(mOriginalNtp);
        when(mTab.getNativePage()).thenReturn(mCurrentNtp);

        // Trigger drag start to capture the disabled NTP.
        mChromeTabbedOnDragListener.onDrag(
                mCompositorViewHolder,
                mockDragEvent(
                        DragEvent.ACTION_DRAG_STARTED,
                        /* isGroupDrag= */ false,
                        /* isMultiTabDrag= */ false));

        // Change the selected tab to a different NTP.
        when(mTabModelSelector.getCurrentTab()).thenReturn(mTab);

        // Trigger drag end.
        mChromeTabbedOnDragListener.onDrag(
                mCompositorViewHolder,
                mockDragEvent(
                        DragEvent.ACTION_DRAG_ENDED,
                        /* isGroupDrag= */ false,
                        /* isMultiTabDrag= */ false));

        // Verify NTP search boxes are re-enabled.
        verify(mOriginalNtp).enableSearchBoxEditText(true);
        verify(mCurrentNtp).enableSearchBoxEditText(true);
    }

    @Test
    public void testOnDrag_ActionDragEnded_ClearsTabToEnableFakeBox() {
        // First drag starts and ends over an NTP.
        when(mCurrentTab.getNativePage()).thenReturn(mOriginalNtp);
        mChromeTabbedOnDragListener.onDrag(
                mCompositorViewHolder,
                mockDragEvent(
                        DragEvent.ACTION_DRAG_STARTED,
                        /* isGroupDrag= */ false,
                        /* isMultiTabDrag= */ false));
        mChromeTabbedOnDragListener.onDrag(
                mCompositorViewHolder,
                mockDragEvent(
                        DragEvent.ACTION_DRAG_ENDED,
                        /* isGroupDrag= */ false,
                        /* isMultiTabDrag= */ false));
        verify(mOriginalNtp, atLeastOnce()).enableSearchBoxEditText(true);
        clearInvocations(mOriginalNtp);

        // A second drag starts and ends over a non-NTP tab. The NTP from the first drag shouldn't
        // be remembered, so it isn't touched again.
        when(mTabModelSelector.getCurrentTab()).thenReturn(mTab);
        mChromeTabbedOnDragListener.onDrag(
                mCompositorViewHolder,
                mockDragEvent(
                        DragEvent.ACTION_DRAG_STARTED,
                        /* isGroupDrag= */ false,
                        /* isMultiTabDrag= */ false));
        mChromeTabbedOnDragListener.onDrag(
                mCompositorViewHolder,
                mockDragEvent(
                        DragEvent.ACTION_DRAG_ENDED,
                        /* isGroupDrag= */ false,
                        /* isMultiTabDrag= */ false));
        verify(mOriginalNtp, never()).enableSearchBoxEditText(true);
    }

    @Test
    @DisableFeatures(ChromeFeatureList.ANDROID_OPEN_INCOGNITO_AS_WINDOW)
    public void testOnDrag_ActionDrop_DifferentModel_Success() {
        verifyDropToDifferentModelSuccess(/* isGroupDrag= */ false, /* isMultiTabDrag= */ false);
    }

    @Test
    @DisableFeatures(ChromeFeatureList.ANDROID_OPEN_INCOGNITO_AS_WINDOW)
    public void testOnDrag_ActionDrop_DifferentModel_Success_TabGroup() {
        verifyDropToDifferentModelSuccess(/* isGroupDrag= */ true, /* isMultiTabDrag= */ false);
    }

    @Test
    @DisableFeatures(ChromeFeatureList.ANDROID_OPEN_INCOGNITO_AS_WINDOW)
    public void testOnDrag_ActionDrop_DifferentModel_Success_MultiTab() {
        verifyDropToDifferentModelSuccess(/* isGroupDrag= */ false, /* isMultiTabDrag= */ true);
    }

    @Test
    @Config(qualifiers = "sw600dp")
    @EnableFeatures(ChromeFeatureList.ANDROID_OPEN_INCOGNITO_AS_WINDOW)
    public void testOnDrag_ActionDrop_DifferentModel_Fail_IncognitoAsNewWindow() {
        IncognitoUtils.setShouldOpenIncognitoAsWindowForTesting(true);
        verifyDropToDifferentModelFailed(/* isGroupDrag= */ false, /* isMultiTabDrag= */ false);
    }

    @Test
    @Config(qualifiers = "sw600dp")
    @EnableFeatures(ChromeFeatureList.ANDROID_OPEN_INCOGNITO_AS_WINDOW)
    public void testOnDrag_ActionDrop_DifferentModel_Fail_TabGroup_IncognitoAsNewWindow() {
        IncognitoUtils.setShouldOpenIncognitoAsWindowForTesting(true);
        verifyDropToDifferentModelFailed(/* isGroupDrag= */ true, /* isMultiTabDrag= */ false);
    }

    @Test
    @Config(qualifiers = "sw600dp")
    @EnableFeatures(ChromeFeatureList.ANDROID_OPEN_INCOGNITO_AS_WINDOW)
    public void testOnDrag_ActionDrop_DifferentModel_Fail_MultiTab_IncognitoAsNewWindow() {
        IncognitoUtils.setShouldOpenIncognitoAsWindowForTesting(true);
        verifyDropToDifferentModelFailed(/* isGroupDrag= */ false, /* isMultiTabDrag= */ true);
    }

    private void verifyDropToDifferentModelSuccess(boolean isGroupDrag, boolean isMultiTabDrag) {
        // Destination tab model is incognito.
        when(mTabModelSelector.getCurrentModel()).thenReturn(mIncognitoTabModel);
        when(mIncognitoTabModel.isIncognitoBranded()).thenReturn(true);

        // Setup drag drop global state.
        setGlobalStateData(isGroupDrag, isMultiTabDrag);

        // Verify action drop is success.
        verifyActionDropSuccess(isGroupDrag, isMultiTabDrag);
    }

    private void verifyDropToDifferentModelFailed(boolean isGroupDrag, boolean isMultiTabDrag) {
        // Setup drag drop global state.
        setGlobalStateData(isGroupDrag, isMultiTabDrag);

        // Destination tab model is incognito.
        when(mTabModelSelector.getCurrentModel()).thenReturn(mIncognitoTabModel);
        when(mIncognitoTabModel.isIncognitoBranded()).thenReturn(true);

        // Call drag start to set states.
        assertTrue(
                "Drag started should return true.",
                mChromeTabbedOnDragListener.onDrag(
                        mCompositorViewHolder,
                        mockDragEvent(DragEvent.ACTION_DRAG_STARTED, isGroupDrag, isMultiTabDrag)));

        // Drop should return false.
        when(mMultiInstanceManager.getCurrentInstanceId()).thenReturn(2);
        when(mLayoutStateProvider.isLayoutVisible(LayoutType.HUB)).thenReturn(false);

        // Verify action drop is failed.
        assertFalse(
                "Action drop should return false",
                mChromeTabbedOnDragListener.onDrag(
                        mCompositorViewHolder,
                        mockDragEvent(DragEvent.ACTION_DROP, isGroupDrag, isMultiTabDrag)));

        // Assert we do not notify that Chrome has handled the drop.
        assertFalse(
                "Should not notify that Chrome handled drop when false returned.",
                DragDropGlobalState.didChromeHandleDrop());
    }

    private DragEvent mockDragEvent(int action, boolean isGroupDrag, boolean isMultiTabDrag) {
        ClipDescription clipDescription;
        if (isGroupDrag) {
            clipDescription = mTabGroupClipDescription;
        } else if (isMultiTabDrag) {
            clipDescription = mMultiTabClipDescription;
        } else {
            clipDescription = mTabClipDescription;
        }
        return mockDragEvent(action, clipDescription);
    }

    private DragEvent mockDragEvent(int action, ClipDescription clipDescription) {
        DragEvent event = Mockito.mock(DragEvent.class);
        when(event.getClipDescription()).thenReturn(clipDescription);
        doReturn(action).when(event).getAction();
        return event;
    }

    private void setGlobalStateData(boolean isGroupDrag, boolean isMultiTabDrag) {
        if (isGroupDrag) {
            when(mDragDropGlobalState.getData())
                    .thenReturn(
                            new ChromeTabGroupDropDataAndroid.Builder()
                                    .withTabGroupMetadata(mTabGroupMetadata)
                                    .withTabs(Collections.singletonList(mTab))
                                    .build());
        } else if (isMultiTabDrag) {
            when(mDragDropGlobalState.getData())
                    .thenReturn(
                            new ChromeMultiTabDropDataAndroid.Builder()
                                    .withTabs(Collections.singletonList(mTab))
                                    .build());
        } else {
            when(mDragDropGlobalState.getData())
                    .thenReturn(new ChromeTabDropDataAndroid.Builder().withTab(mTab).build());
        }
    }

    private String getTabSelectionType(boolean isGroupDrag, boolean isMultiTabDrag) {
        if (isGroupDrag) {
            return "TabGroup";
        } else if (isMultiTabDrag) {
            return "MultiTab";
        } else {
            return "Tab";
        }
    }
}
