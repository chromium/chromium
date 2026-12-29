// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.compositor.layouts;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotEquals;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.clearInvocations;
import static org.mockito.Mockito.doAnswer;
import static org.mockito.Mockito.doNothing;
import static org.mockito.Mockito.doReturn;
import static org.mockito.Mockito.lenient;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.reset;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;

import android.content.Context;
import android.content.res.Resources;
import android.graphics.Color;
import android.util.DisplayMetrics;

import org.jni_zero.JniRawPtr;
import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.Captor;
import org.mockito.Mock;
import org.mockito.Spy;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;
import org.robolectric.shadows.ShadowLooper;

import org.chromium.base.CallbackUtils;
import org.chromium.base.UserDataHost;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.SettableNonNullObservableSupplier;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.chrome.browser.browser_controls.BrowserControlsOffsetTagsInfo;
import org.chromium.chrome.browser.browser_controls.BrowserControlsStateProvider;
import org.chromium.chrome.browser.browser_controls.BrowserControlsStateProvider.ControlsPosition;
import org.chromium.chrome.browser.compositor.scene_layer.StaticTabContent;
import org.chromium.chrome.browser.compositor.scene_layer.StaticTabPane;
import org.chromium.chrome.browser.compositor.scene_layer.StaticTabSceneLayer;
import org.chromium.chrome.browser.compositor.scene_layer.StaticTabSceneLayerJni;
import org.chromium.chrome.browser.compositor.scene_layer.StaticTabSceneProperties;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.layouts.animation.CompositorAnimationHandler;
import org.chromium.chrome.browser.layouts.scene_layer.SceneLayer;
import org.chromium.chrome.browser.layouts.scene_layer.SceneLayerJni;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabObserver;
import org.chromium.chrome.browser.tab.TabSelectionType;
import org.chromium.chrome.browser.tab_ui.TabContentManager;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.tabmodel.TabModelObserver;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;
import org.chromium.content_public.browser.WebContents;
import org.chromium.ui.modelutil.PropertyModel;
import org.chromium.url.GURL;
import org.chromium.url.JUnitTestGURLs;

import java.util.Arrays;
import java.util.Collections;
import java.util.List;

/** Unit tests for {@link StaticLayout}. */
@RunWith(BaseRobolectricTestRunner.class)
public class StaticLayoutUnitTest {

    private static final int TAB1_ID = 0;
    private static final int TAB2_ID = 789;
    private static final String TAB1_URL = JUnitTestGURLs.URL_1.getSpec();
    private static final String TAB2_URL = JUnitTestGURLs.URL_2.getSpec();

    private static final int BACKGROUND_COLOR = Color.WHITE;

    @Rule
    public final MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Mock private Context mContext;
    @Mock private Resources mResources;
    @Mock private DisplayMetrics mDisplayMetrics;
    @Mock private LayoutUpdateHost mUpdateHost;
    @Mock private LayoutRenderHost mRenderHost;
    @Mock StaticTabSceneLayer mStaticTabSceneLayer;

    @Mock private TabContentManager mTabContentManager;

    @Mock private TabModelSelector mTabModelSelector;
    @Spy private TabModel mTabModel;
    @Captor private ArgumentCaptor<TabModelObserver> mTabModelObserverCaptor;

    @Mock private BrowserControlsStateProvider mBrowserControlsStateProvider;

    @Captor
    private ArgumentCaptor<BrowserControlsStateProvider.Observer>
            mBrowserControlsStateProviderObserverCaptor;

    private final UserDataHost mUserDataHost = new UserDataHost();

    private Tab mTab1;
    private Tab mTab2;
    @Captor private ArgumentCaptor<TabObserver> mTabObserverCaptor;

    private final SettableNonNullObservableSupplier<Long> mFrameRequestSupplier =
            ObservableSuppliers.createNonNull(0L);

    private StaticLayout mStaticLayout;
    private PropertyModel mModel;
    private SettableNonNullObservableSupplier<Boolean> mNeedsOffsetTagsSupplier;

    @Before
    public void setUp() {
        CompositorAnimationHandler.setTestingMode(true);

        mTab1 = prepareTab(TAB1_ID, new GURL(TAB1_URL));
        mTab2 = prepareTab(TAB2_ID, new GURL(TAB2_URL));

        doReturn(mResources).when(mContext).getResources();
        doReturn(mDisplayMetrics).when(mResources).getDisplayMetrics();
        mDisplayMetrics.density = 1;

        doReturn(mTabModel).when(mTabModel).getComprehensiveModel();
        doAnswer(invocation -> List.of(mTab1, mTab2).iterator()).when(mTabModel).iterator();
        doNothing().when(mTab1).addObserver(mTabObserverCaptor.capture());
        doNothing().when(mTab2).addObserver(mTabObserverCaptor.capture());

        doReturn(mTab1).when(mTabModelSelector).getCurrentTab();
        doReturn(ObservableSuppliers.createMonotonic(mTabModel))
                .when(mTabModelSelector)
                .getCurrentTabModelSupplier();
        doReturn(Arrays.asList(mTabModel)).when(mTabModelSelector).getModels();
        doNothing().when(mTabModel).addObserver(mTabModelObserverCaptor.capture());

        doNothing()
                .when(mBrowserControlsStateProvider)
                .addObserver(mBrowserControlsStateProviderObserverCaptor.capture());
        doNothing().when(mTabContentManager).updateVisibleIds(any(), anyInt());
        mNeedsOffsetTagsSupplier = ObservableSuppliers.createNonNull(true);
        mStaticLayout =
                new StaticLayout(
                        mContext,
                        mUpdateHost,
                        mRenderHost,
                        mFrameRequestSupplier,
                        CallbackUtils.emptyRunnable(),
                        mTabModelSelector,
                        mTabContentManager,
                        mBrowserControlsStateProvider,
                        mStaticTabSceneLayer,
                        mNeedsOffsetTagsSupplier);
        mModel = mStaticLayout.getModelForTesting();
        assertEquals(Color.TRANSPARENT, mModel.get(StaticTabSceneProperties.BACKGROUND_COLOR));
        assertTrue(mModel.get(StaticTabSceneProperties.PANES).isEmpty());
        mStaticLayout.setIsActive(true);

        initAndAssertAllDependencies();

        mStaticLayout.show(System.currentTimeMillis(), false);
        initAndAssertAllProperties();
        // Reset calls to the mock as it will have been called during init.
        reset(mTabContentManager);
    }

    @After
    public void tearDown() {
        CompositorAnimationHandler.setTestingMode(false);
        mStaticLayout.destroy();
    }

    private void initAndAssertAllDependencies() {
        assertEquals(mTabModelSelector, mStaticLayout.getTabModelSelectorForTesting());
        assertEquals(mTabContentManager, mStaticLayout.getTabContentManagerForTesting());

        assertEquals(
                mBrowserControlsStateProvider,
                mStaticLayout.getBrowserControlsStateProviderForTesting());
    }

    @SuppressWarnings("DirectInvocationOnMock")
    private void initAndAssertAllProperties() {
        assertEquals(mTab1, mTabModelSelector.getCurrentTab());
        assertEquals(BACKGROUND_COLOR, mModel.get(StaticTabSceneProperties.BACKGROUND_COLOR));

        // The tab is shown alone: one pane without bounds, with the tab as its content.
        assertEquals(
                Collections.singletonList(
                        StaticTabPane.unbounded(
                                new StaticTabContent(
                                        TAB1_ID, BACKGROUND_COLOR, /* canUseLiveTexture= */ true))),
                mModel.get(StaticTabSceneProperties.PANES));
    }

    /** Returns the id of the tab that the layout shows, or Tab.INVALID_TAB_ID if it shows none. */
    private int getShownTabId() {
        List<StaticTabPane> panes = mModel.get(StaticTabSceneProperties.PANES);
        return panes.isEmpty() ? Tab.INVALID_TAB_ID : panes.get(0).content.tabId;
    }

    /** Returns whether the tab that the layout shows can use its live texture. */
    private boolean canShownTabUseLiveTexture() {
        List<StaticTabPane> panes = mModel.get(StaticTabSceneProperties.PANES);
        assertEquals(1, panes.size());
        return panes.get(0).content.canUseLiveTexture;
    }

    private Tab prepareTab(int id, GURL url) {
        Tab tab = mock(Tab.class);
        lenient().doReturn(id).when(tab).getId();
        lenient().doReturn(url).when(tab).getUrl();
        WebContents webContents = mock(WebContents.class);
        lenient().doReturn(BACKGROUND_COLOR).when(tab).getBackgroundColor();
        lenient().doReturn(webContents).when(tab).getWebContents();
        lenient().doReturn(true).when(tab).isInitialized();
        lenient().when(tab.getUserDataHost()).thenReturn(mUserDataHost);
        return tab;
    }

    private TabModelObserver getTabModelSelectorTabModelObserverFromCaptor() {
        // Index 1 captured the TabModelSelectorTabObserver.
        return mTabModelObserverCaptor.getAllValues().get(0);
    }

    @Test
    @DisableFeatures(ChromeFeatureList.CONTROLS_IN_BROWSER)
    public void testOnControlsOffsetChanged() {
        final int offset = 10;
        final int height = 150;
        doReturn(offset).when(mBrowserControlsStateProvider).getContentOffset();
        doReturn(height).when(mBrowserControlsStateProvider).getTopControlsHeight();

        mBrowserControlsStateProviderObserverCaptor
                .getValue()
                .onControlsOffsetChanged(0, 0, false, 0, 0, false, true, false);
        assertEquals(offset, (int) mModel.get(StaticTabSceneProperties.CONTENT_OFFSET_Y));
        mModel.set(StaticTabSceneProperties.CONTENT_OFFSET_Y, 0);

        mBrowserControlsStateProviderObserverCaptor
                .getValue()
                .onControlsOffsetChanged(0, 0, false, 0, 0, false, false, true);
        assertEquals(offset, (int) mModel.get(StaticTabSceneProperties.CONTENT_OFFSET_Y));
        mModel.set(StaticTabSceneProperties.CONTENT_OFFSET_Y, 0);

        mBrowserControlsStateProviderObserverCaptor
                .getValue()
                .onControlsOffsetChanged(0, 0, false, 0, 0, false, false, false);
        assertEquals(height, (int) mModel.get(StaticTabSceneProperties.CONTENT_OFFSET_Y));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CONTROLS_IN_BROWSER)
    public void testOnControlsOffsetChanged_controlsInBrowser_requestNewFrameUsesTopHeight() {
        final int height = 150;
        doReturn(height).when(mBrowserControlsStateProvider).getTopControlsHeight();

        // The content OffsetTag applies the controls offset, so the browser must not apply it too.
        mBrowserControlsStateProviderObserverCaptor
                .getValue()
                .onControlsOffsetChanged(0, 0, false, 0, 0, false, true, false);
        assertEquals(height, (int) mModel.get(StaticTabSceneProperties.CONTENT_OFFSET_Y));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CONTROLS_IN_BROWSER)
    public void testOnControlsOffsetChanged_controlsInBrowser_visibilityForcedUsesContentOffset() {
        final int offset = 10;
        doReturn(offset).when(mBrowserControlsStateProvider).getContentOffset();

        // Forced visibility removes the OffsetTags, so the browser positions the content.
        mBrowserControlsStateProviderObserverCaptor
                .getValue()
                .onControlsOffsetChanged(0, 0, false, 0, 0, false, false, true);
        assertEquals(offset, (int) mModel.get(StaticTabSceneProperties.CONTENT_OFFSET_Y));
        mModel.set(StaticTabSceneProperties.CONTENT_OFFSET_Y, 0);

        mBrowserControlsStateProviderObserverCaptor
                .getValue()
                .onControlsOffsetChanged(0, 0, false, 0, 0, false, true, true);
        assertEquals(offset, (int) mModel.get(StaticTabSceneProperties.CONTENT_OFFSET_Y));
    }

    @Test
    public void testAnimatedPositionChange_setsContentOffsetToNewTopHeight() {
        final int height = 150;
        mModel.set(StaticTabSceneProperties.CONTENT_OFFSET_Y, 0);
        doReturn(height).when(mBrowserControlsStateProvider).getTopControlsHeight();
        doReturn(true)
                .when(mBrowserControlsStateProvider)
                .shouldAnimateBrowserControlsHeightChanges();
        doReturn(false).when(mBrowserControlsStateProvider).isVisibilityForced();

        mBrowserControlsStateProviderObserverCaptor
                .getValue()
                .onControlsPositionChanged(ControlsPosition.TOP);
        assertEquals(height, (int) mModel.get(StaticTabSceneProperties.CONTENT_OFFSET_Y));
    }

    @Test
    public void testNonAnimatedPositionChange_doesNotOverrideContentOffset() {
        final int contentOffset = 10;
        mModel.set(StaticTabSceneProperties.CONTENT_OFFSET_Y, contentOffset);

        // Not animating: offsets were already pushed by onControlsOffsetChanged.
        doReturn(false)
                .when(mBrowserControlsStateProvider)
                .shouldAnimateBrowserControlsHeightChanges();
        mBrowserControlsStateProviderObserverCaptor
                .getValue()
                .onControlsPositionChanged(ControlsPosition.TOP);
        assertEquals(contentOffset, (int) mModel.get(StaticTabSceneProperties.CONTENT_OFFSET_Y));
    }

    @Test
    public void testAnimatedPositionChange_visibilityForced_doesNotOverrideContentOffset() {
        final int contentOffset = 10;
        mModel.set(StaticTabSceneProperties.CONTENT_OFFSET_Y, contentOffset);

        // Forced visibility: the browser applies the content offset itself.
        doReturn(true)
                .when(mBrowserControlsStateProvider)
                .shouldAnimateBrowserControlsHeightChanges();
        doReturn(true).when(mBrowserControlsStateProvider).isVisibilityForced();
        mBrowserControlsStateProviderObserverCaptor
                .getValue()
                .onControlsPositionChanged(ControlsPosition.TOP);
        assertEquals(contentOffset, (int) mModel.get(StaticTabSceneProperties.CONTENT_OFFSET_Y));
    }

    @Test
    public void testTabSelection() {
        assertNotEquals(mTab2.getId(), getShownTabId());

        getTabModelSelectorTabModelObserverFromCaptor()
                .didSelectTab(mTab2, TabSelectionType.FROM_USER, TAB1_ID);

        assertEquals(mTab2.getId(), getShownTabId());
        assertTrue(canShownTabUseLiveTexture());
        verify(mTabContentManager).updateVisibleIds(eq(Collections.emptyList()), eq(TAB2_ID));
    }

    @Test
    public void testTabSelectionInactive() {
        mStaticLayout.setIsActive(false);
        assertNotEquals(mTab2.getId(), getShownTabId());

        getTabModelSelectorTabModelObserverFromCaptor()
                .didSelectTab(mTab2, TabSelectionType.FROM_USER, TAB1_ID);

        assertEquals(mTab2.getId(), getShownTabId());
        assertTrue(canShownTabUseLiveTexture());
        verify(mTabContentManager, never()).updateVisibleIds(any(), anyInt());
    }

    @Test
    public void testTabSelectionNativeTab() {
        assertNotEquals(mTab2.getId(), getShownTabId());
        doReturn(true).when(mTab2).isNativePage();

        getTabModelSelectorTabModelObserverFromCaptor()
                .didSelectTab(mTab2, TabSelectionType.FROM_USER, TAB1_ID);

        assertEquals(mTab2.getId(), getShownTabId());
        assertFalse(canShownTabUseLiveTexture());
        verify(mTabContentManager)
                .updateVisibleIds(eq(Collections.singletonList(TAB2_ID)), eq(TAB2_ID));
    }

    @Test
    public void testSetStaticTab_SyncsLiveTextureOnInactiveSelection() {
        mStaticLayout.setIsActive(false);
        getTabModelSelectorTabModelObserverFromCaptor()
                .didSelectTab(mTab2, TabSelectionType.FROM_USER, TAB1_ID);

        assertEquals(TAB2_ID, getShownTabId());
        assertTrue(canShownTabUseLiveTexture());
        verify(mTabContentManager, never()).updateVisibleIds(any(), anyInt());

        doReturn(true).when(mTab2).isNativePage();
        doReturn(mTab2).when(mTabModelSelector).getCurrentTab();

        mStaticLayout.setIsActive(true);
        mStaticLayout.show(0, false);

        assertFalse(canShownTabUseLiveTexture());
        verify(mTabContentManager)
                .updateVisibleIds(eq(Collections.singletonList(TAB2_ID)), eq(TAB2_ID));
    }

    @Test
    public void testTabSelection_SameTab() {
        getTabModelSelectorTabModelObserverFromCaptor()
                .didSelectTab(mTab1, TabSelectionType.FROM_USER, TAB1_ID);

        verify(mTabContentManager).updateVisibleIds(eq(Collections.emptyList()), eq(TAB1_ID));
    }

    @Test
    public void testTabOnShown() {
        assertNotEquals(TAB2_ID, getShownTabId());

        // Index 1 is the TabObserver for mTab2.
        mTabObserverCaptor.getAllValues().get(1).onShown(mTab2, TabSelectionType.FROM_USER);
        assertEquals(TAB2_ID, getShownTabId());
        assertTrue(canShownTabUseLiveTexture());

        verify(mTabContentManager).updateVisibleIds(eq(Collections.emptyList()), eq(TAB2_ID));
    }

    @Test
    public void testTabOnContentChanged() {
        // Index 0 is the TabObserver for mTab1.
        mTabObserverCaptor.getAllValues().get(0).onContentChanged(mTab1);
        assertTrue(canShownTabUseLiveTexture());

        verify(mTabContentManager).updateVisibleIds(eq(Collections.emptyList()), eq(TAB1_ID));
    }

    @Test
    public void testTabOnUrlUpdated_NativeAndWebUiTransition() {
        // Transition active tab from regular/WebUI URL to chrome-native:// URL.
        doReturn(new GURL("chrome-native://bookmarks/")).when(mTab1).getUrl();
        mTabObserverCaptor.getValue().onUrlUpdated(mTab1);
        assertFalse(canShownTabUseLiveTexture());
        verify(mTabContentManager)
                .updateVisibleIds(eq(Collections.singletonList(TAB1_ID)), eq(TAB1_ID));

        reset(mTabContentManager);

        // Transition back to chrome:// WebUI URL.
        doReturn(new GURL("chrome://bookmarks/")).when(mTab1).getUrl();
        mTabObserverCaptor.getValue().onUrlUpdated(mTab1);
        assertTrue(canShownTabUseLiveTexture());
        verify(mTabContentManager).updateVisibleIds(eq(Collections.emptyList()), eq(TAB1_ID));
    }

    @Test
    public void testTabOnUrlUpdated_IsNativePageToggle() {
        // Toggle isNativePage() on a chrome:// URL (without changing URL scheme).
        doReturn(new GURL("chrome://bookmarks/")).when(mTab1).getUrl();
        doReturn(true).when(mTab1).isNativePage();
        mTabObserverCaptor.getValue().onUrlUpdated(mTab1);
        assertFalse(canShownTabUseLiveTexture());
        verify(mTabContentManager)
                .updateVisibleIds(eq(Collections.singletonList(TAB1_ID)), eq(TAB1_ID));

        reset(mTabContentManager);

        doReturn(false).when(mTab1).isNativePage();
        mTabObserverCaptor.getValue().onUrlUpdated(mTab1);
        assertTrue(canShownTabUseLiveTexture());
        verify(mTabContentManager).updateVisibleIds(eq(Collections.emptyList()), eq(TAB1_ID));
    }

    @Test
    public void testTabOnUrlUpdated_NoOpWhenLiveTextureUnchanged() {
        doReturn(new GURL(TAB2_URL)).when(mTab1).getUrl();
        mTabObserverCaptor.getValue().onUrlUpdated(mTab1);
        assertTrue(canShownTabUseLiveTexture());
        verify(mTabContentManager, never()).updateVisibleIds(any(), anyInt());
    }

    @Test
    public void testTabOnUrlUpdated_NoOpForNonActiveTab() {
        // mTab1 is active; updating mTab2's URL must not affect mModel.
        mTabObserverCaptor.getValue().onUrlUpdated(mTab2);
        assertTrue(canShownTabUseLiveTexture());
        verify(mTabContentManager, never()).updateVisibleIds(any(), anyInt());
    }

    @Test
    public void testTabOnContentChanged_NoOpForNonActiveTab() {
        // Act: mTab1 is shown, and the content of mTab2 changes.
        mTabObserverCaptor.getValue().onContentChanged(mTab2);

        // Assert: mTab1 is still shown.
        assertEquals(TAB1_ID, getShownTabId());
        verify(mTabContentManager, never()).updateVisibleIds(any(), anyInt());
    }

    @Test
    public void testTabOnDestroyed_NoOpForNonActiveTab() {
        // Act: mTab1 is shown, and mTab2 is destroyed.
        mTabObserverCaptor.getValue().onDestroyed(mTab2);

        // Assert: mTab1 is still shown.
        assertEquals(TAB1_ID, getShownTabId());
        assertEquals(BACKGROUND_COLOR, mModel.get(StaticTabSceneProperties.BACKGROUND_COLOR));
    }

    @Test
    public void testTabOnDestroyed_OneOfTwoPanes() {
        // Arrange: the scene has a pane for mTab1 and a pane for mTab2. StaticLayout cannot show
        // two tabs by itself yet, so the test writes the panes into its model.
        StaticTabPane firstPane =
                StaticTabPane.unbounded(
                        new StaticTabContent(
                                TAB1_ID, BACKGROUND_COLOR, /* canUseLiveTexture= */ true));
        StaticTabPane secondPane =
                StaticTabPane.unbounded(
                        new StaticTabContent(
                                TAB2_ID, BACKGROUND_COLOR, /* canUseLiveTexture= */ false));
        mModel.set(StaticTabSceneProperties.PANES, List.of(firstPane, secondPane));

        // Act: mTab2 is destroyed.
        mTabObserverCaptor.getValue().onDestroyed(mTab2);

        // Assert: only the pane of mTab1 is left, and the visible ids no longer have mTab2.
        assertEquals(List.of(firstPane), mModel.get(StaticTabSceneProperties.PANES));
        verify(mTabContentManager).updateVisibleIds(eq(Collections.emptyList()), eq(TAB1_ID));
    }

    @Test
    public void testTabOnUrlUpdated_NoOpWhenHiddenInvalidTabId() {
        mStaticLayout.doneHiding();
        assertTrue(mModel.get(StaticTabSceneProperties.PANES).isEmpty());

        mTabObserverCaptor.getValue().onUrlUpdated(mTab1);
        assertTrue(mModel.get(StaticTabSceneProperties.PANES).isEmpty());
        verify(mTabContentManager, never()).updateVisibleIds(any(), anyInt());
    }

    @Test
    public void testTabOnBackgroundColorChanged() {
        mModel.set(StaticTabSceneProperties.BACKGROUND_COLOR, Color.WHITE);

        // Index 0 is the TabObserver for mTab1.
        doReturn(Color.RED).when(mTab1).getBackgroundColor();
        mTabObserverCaptor.getAllValues().get(0).onBackgroundColorChanged(mTab1, Color.RED);

        assertEquals(Color.RED, mModel.get(StaticTabSceneProperties.BACKGROUND_COLOR));
        assertEquals(
                Color.RED,
                mModel.get(StaticTabSceneProperties.PANES).get(0).content.backgroundColor);
    }

    @Test
    public void testDestroy_RemovesObservers() {
        assertTrue(mNeedsOffsetTagsSupplier.hasObservers());

        mStaticLayout.destroy();

        verify(mBrowserControlsStateProvider)
                .removeObserver(mBrowserControlsStateProviderObserverCaptor.getValue());
        assertFalse(mNeedsOffsetTagsSupplier.hasObservers());
    }

    @Test
    public void testOnControlsConstraintsChanged() {
        final int offset = 10;
        doReturn(offset).when(mBrowserControlsStateProvider).getContentOffset();
        BrowserControlsOffsetTagsInfo tagsInfo = new BrowserControlsOffsetTagsInfo();
        mBrowserControlsStateProviderObserverCaptor
                .getValue()
                .onOffsetTagsInfoChanged(null, tagsInfo, 0, false);
        assertEquals(
                tagsInfo.getContentOffsetTag(),
                mModel.get(StaticTabSceneProperties.CONTENT_OFFSET_TAG));
        assertEquals(0, (int) mModel.get(StaticTabSceneProperties.CONTENT_OFFSET_Y));

        tagsInfo = new BrowserControlsOffsetTagsInfo();
        mBrowserControlsStateProviderObserverCaptor
                .getValue()
                .onOffsetTagsInfoChanged(null, tagsInfo, 0, true);
        assertEquals(
                tagsInfo.getContentOffsetTag(),
                mModel.get(StaticTabSceneProperties.CONTENT_OFFSET_TAG));
        assertEquals(offset, (int) mModel.get(StaticTabSceneProperties.CONTENT_OFFSET_Y));
    }

    @Test
    public void testContentOffsetTags_True() {
        mNeedsOffsetTagsSupplier.set(true);
        final int offset = 15;
        doReturn(offset).when(mBrowserControlsStateProvider).getContentOffset();
        BrowserControlsOffsetTagsInfo tagsInfo = new BrowserControlsOffsetTagsInfo();

        mBrowserControlsStateProviderObserverCaptor
                .getValue()
                .onOffsetTagsInfoChanged(null, tagsInfo, 0, true);

        assertEquals(
                "Content offset should be applied when mNeedsOffsetTags is true.",
                offset,
                (int) mModel.get(StaticTabSceneProperties.CONTENT_OFFSET_Y));
        assertEquals(
                "Content offset tag should be updated.",
                tagsInfo.getContentOffsetTag(),
                mModel.get(StaticTabSceneProperties.CONTENT_OFFSET_TAG));
    }

    @Test
    public void testContentOffsetTags_False() {
        mNeedsOffsetTagsSupplier.set(false);
        final int offset = 15;
        doReturn(offset).when(mBrowserControlsStateProvider).getContentOffset();
        BrowserControlsOffsetTagsInfo tagsInfo = new BrowserControlsOffsetTagsInfo();

        mBrowserControlsStateProviderObserverCaptor
                .getValue()
                .onOffsetTagsInfoChanged(null, tagsInfo, 0, true);

        assertEquals(
                "Content offset should be applied when mNeedsOffsetTags is false.",
                offset,
                (int) mModel.get(StaticTabSceneProperties.CONTENT_OFFSET_Y));
        assertNull(
                "Content offset tag should not be updated.",
                mModel.get(StaticTabSceneProperties.CONTENT_OFFSET_TAG));
    }

    @Test
    public void testContentOffsetTags_Toggled() {
        final int offset = 20;
        doReturn(offset).when(mBrowserControlsStateProvider).getContentOffset();
        BrowserControlsOffsetTagsInfo tagsInfo = new BrowserControlsOffsetTagsInfo();

        // Initially true
        mNeedsOffsetTagsSupplier.set(true);
        mBrowserControlsStateProviderObserverCaptor
                .getValue()
                .onOffsetTagsInfoChanged(null, tagsInfo, 0, true);
        assertEquals(
                "Content offset should be applied when mNeedsOffsetTags is true.",
                offset,
                (int) mModel.get(StaticTabSceneProperties.CONTENT_OFFSET_Y));
        assertEquals(
                "Content offset tag should be updated.",
                tagsInfo.getContentOffsetTag(),
                mModel.get(StaticTabSceneProperties.CONTENT_OFFSET_TAG));

        // The update to new offset tag is not happening immediately; the update will be deferred to
        // compositorMCP.
        verify(mStaticTabSceneLayer, times(0)).update(mModel);

        // Toggle to false
        mNeedsOffsetTagsSupplier.set(false);
        mBrowserControlsStateProviderObserverCaptor
                .getValue()
                .onOffsetTagsInfoChanged(null, tagsInfo, 0, true);
        assertEquals(
                "Content offset should still be applied even when mNeedsOffsetTags is false.",
                offset,
                (int) mModel.get(StaticTabSceneProperties.CONTENT_OFFSET_Y));
        assertEquals(
                "Content offset tag should not be updated.",
                null,
                mModel.get(StaticTabSceneProperties.CONTENT_OFFSET_TAG));

        // The update to reset offset tag will happen immediately.
        verify(mStaticTabSceneLayer).update(mModel);
        clearInvocations(mStaticTabSceneLayer);

        // Toggle back to true
        mNeedsOffsetTagsSupplier.set(true);
        mBrowserControlsStateProviderObserverCaptor
                .getValue()
                .onOffsetTagsInfoChanged(null, tagsInfo, 0, true);
        assertEquals(
                "Content offset should be applied after toggling mNeedsOffsetTags back to true.",
                offset,
                (int) mModel.get(StaticTabSceneProperties.CONTENT_OFFSET_Y));
        assertEquals(
                "Content offset tag should be updated.",
                tagsInfo.getContentOffsetTag(),
                mModel.get(StaticTabSceneProperties.CONTENT_OFFSET_TAG));

        // The update will be handled by compositorMCP.
        verify(mStaticTabSceneLayer, times(0)).update(mModel);
    }

    @Test
    public void testSetContentOffsetX() {
        int contentOffsetX = 125;
        mStaticLayout.setContentOffsetX(contentOffsetX);

        assertEquals(
                "Unexpected CONTENT_OFFSET_X.",
                contentOffsetX,
                mModel.get(StaticTabSceneProperties.CONTENT_OFFSET_X),
                0);
    }

    @Test
    public void testSetIsActive() {
        // Arrange: the layout was made the active layout in setUp().
        assertTrue(mModel.get(StaticTabSceneProperties.IS_ACTIVE_LAYOUT));

        // Act: the layout stops being the active layout.
        mStaticLayout.setIsActive(false);

        // Assert: the scene is not the one of an active layout.
        assertFalse(mModel.get(StaticTabSceneProperties.IS_ACTIVE_LAYOUT));
    }

    @Test
    public void testBackgroundColorResetOnDoneHidingAndTabRemoval() {
        mModel.set(StaticTabSceneProperties.BACKGROUND_COLOR, Color.WHITE);

        mStaticLayout.doneHiding();
        assertTrue(mModel.get(StaticTabSceneProperties.PANES).isEmpty());
        assertEquals(Color.TRANSPARENT, mModel.get(StaticTabSceneProperties.BACKGROUND_COLOR));

        // Reset via onDestroyed.
        mStaticLayout.show(0, false);
        assertEquals(BACKGROUND_COLOR, mModel.get(StaticTabSceneProperties.BACKGROUND_COLOR));
        mTabObserverCaptor.getAllValues().get(0).onDestroyed(mTab1);
        assertTrue(mModel.get(StaticTabSceneProperties.PANES).isEmpty());
        assertEquals(Color.TRANSPARENT, mModel.get(StaticTabSceneProperties.BACKGROUND_COLOR));

        // Reset via onTabUnregistered.
        mStaticLayout.show(0, false);
        assertEquals(BACKGROUND_COLOR, mModel.get(StaticTabSceneProperties.BACKGROUND_COLOR));
        ShadowLooper.idleMainLooper();
        mTabModelObserverCaptor.getAllValues().get(1).tabRemoved(mTab1);
        assertTrue(mModel.get(StaticTabSceneProperties.PANES).isEmpty());
        assertEquals(Color.TRANSPARENT, mModel.get(StaticTabSceneProperties.BACKGROUND_COLOR));
    }

    @Test
    public void testConstructor_DisablesStaticLayer() {
        SceneLayer.Natives sceneLayerJni = mock(SceneLayer.Natives.class);
        StaticTabSceneLayer.Natives staticTabSceneLayerJni =
                mock(StaticTabSceneLayer.Natives.class);
        SceneLayerJni.setInstanceForTesting(sceneLayerJni);
        StaticTabSceneLayerJni.setInstanceForTesting(staticTabSceneLayerJni);
        final SceneLayer[] capturedLayer = new SceneLayer[1];
        doAnswer(
                        invocation -> {
                            capturedLayer[0] = (SceneLayer) invocation.getArguments()[0];
                            capturedLayer[0].setNativePtr(1L);
                            return JniRawPtr.createForTesting(1L);
                        })
                .when(staticTabSceneLayerJni)
                .init(any(), eq(false));
        doAnswer(
                        invocation -> {
                            capturedLayer[0].setNativePtr(0L);
                            return null;
                        })
                .when(sceneLayerJni)
                .destroy(1L);

        StaticLayout layout =
                new StaticLayout(
                        mContext,
                        mUpdateHost,
                        mRenderHost,
                        mFrameRequestSupplier,
                        CallbackUtils.emptyRunnable(),
                        mTabModelSelector,
                        mTabContentManager,
                        mBrowserControlsStateProvider,
                        mNeedsOffsetTagsSupplier);
        verify(staticTabSceneLayerJni).init(any(), eq(false));
        assertTrue(layout.getSceneLayer() instanceof StaticTabSceneLayer);
        layout.destroy();
    }
}
