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
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.reset;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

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
import org.robolectric.shadows.ShadowLooper;

import org.chromium.base.CallbackUtils;
import org.chromium.base.UserDataHost;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.SettableNonNullObservableSupplier;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.chrome.browser.browser_controls.BrowserControlsOffsetTagsInfo;
import org.chromium.chrome.browser.browser_controls.BrowserControlsStateProvider;
import org.chromium.chrome.browser.browser_controls.BrowserControlsStateProvider.ControlsPosition;
import org.chromium.chrome.browser.compositor.layouts.components.LayoutTab;
import org.chromium.chrome.browser.compositor.scene_layer.StaticTabSceneLayer;
import org.chromium.chrome.browser.compositor.scene_layer.StaticTabSceneLayerJni;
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
import org.chromium.chrome.browser.ui.native_page.NativePage;
import org.chromium.content_public.browser.RenderWidgetHostView;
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
    private static final int POSITION1 = 0;
    private static final int POSITION2 = 1;
    private static final String TAB1_URL = JUnitTestGURLs.URL_1.getSpec();
    private static final String TAB2_URL = JUnitTestGURLs.URL_2.getSpec();

    private static final int BACKGROUND_COLOR = Color.WHITE;

    @Rule public final MockitoRule mMockitoRule = MockitoJUnit.rule();
    @Mock private Context mContext;
    @Mock private Resources mResources;
    @Mock private DisplayMetrics mDisplayMetrics;
    @Mock private LayoutUpdateHost mUpdateHost;
    @Mock private LayoutRenderHost mRenderHost;
    @Mock StaticTabSceneLayer mStaticTabSceneLayer;

    @Mock private TabContentManager mTabContentManager;
    @Mock private NativePage mNativePage;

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
    private CompositorAnimationHandler mCompositorAnimationHandler;

    private StaticLayout mStaticLayout;
    private PropertyModel mModel;
    private SettableNonNullObservableSupplier<Boolean> mNeedsOffsetTagsSupplier;

    @Before
    public void setUp() {
        mCompositorAnimationHandler = new CompositorAnimationHandler(mUpdateHost::requestUpdate);
        CompositorAnimationHandler.setTestingMode(true);

        mTab1 = prepareTab(TAB1_ID, new GURL(TAB1_URL));
        mTab2 = prepareTab(TAB2_ID, new GURL(TAB2_URL));

        doReturn(mResources).when(mContext).getResources();
        doReturn(mDisplayMetrics).when(mResources).getDisplayMetrics();
        mDisplayMetrics.density = 1;

        doReturn(mTabModel).when(mTabModel).getComprehensiveModel();
        doReturn(2).when(mTabModel).getCount();
        doReturn(mTab1).when(mTabModel).getTabAt(0);
        doReturn(mTab2).when(mTabModel).getTabAt(1);
        doAnswer(invocation -> List.of(mTab1, mTab2).iterator()).when(mTabModel).iterator();
        doNothing().when(mTab1).addObserver(mTabObserverCaptor.capture());
        doNothing().when(mTab2).addObserver(mTabObserverCaptor.capture());
        doReturn(POSITION1).when(mTabModel).indexOf(mTab1);
        doReturn(POSITION2).when(mTabModel).indexOf(mTab2);
        doReturn(POSITION1).when(mTabModel).index();

        doReturn(mTab1).when(mTabModelSelector).getCurrentTab();
        doReturn(ObservableSuppliers.createMonotonic(mTabModel))
                .when(mTabModelSelector)
                .getCurrentTabModelSupplier();
        doReturn(ObservableSuppliers.createNullable(mTab1))
                .when(mTabModelSelector)
                .getCurrentTabSupplier();
        doReturn(Arrays.asList(mTabModel)).when(mTabModelSelector).getModels();
        doNothing().when(mTabModel).addObserver(mTabModelObserverCaptor.capture());

        doNothing()
                .when(mBrowserControlsStateProvider)
                .addObserver(mBrowserControlsStateProviderObserverCaptor.capture());
        doNothing().when(mTabContentManager).updateVisibleIds(any(), anyInt());
        doReturn(mCompositorAnimationHandler).when(mUpdateHost).getAnimationHandler();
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
        assertEquals(Color.TRANSPARENT, mModel.get(LayoutTab.BACKGROUND_COLOR));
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
        assertEquals(TAB1_ID, mModel.get(LayoutTab.TAB_ID));
        assertEquals(BACKGROUND_COLOR, mModel.get(LayoutTab.BACKGROUND_COLOR));

        assertTrue(mModel.get(LayoutTab.CAN_USE_LIVE_TEXTURE));
    }

    private Tab prepareTab(int id, GURL url) {
        Tab tab = mock(Tab.class);
        doReturn(id).when(tab).getId();
        doReturn(false).when(tab).isIncognito();
        doReturn(url).when(tab).getUrl();
        doReturn(false).when(tab).isNativePage();
        WebContents webContents = mock(WebContents.class);
        RenderWidgetHostView rwhv = mock(RenderWidgetHostView.class);
        doReturn(rwhv).when(webContents).getRenderWidgetHostView();
        doReturn(BACKGROUND_COLOR).when(rwhv).getBackgroundColor();
        doReturn(BACKGROUND_COLOR).when(tab).getBackgroundColor();
        doReturn(webContents).when(tab).getWebContents();
        doReturn(true).when(tab).isInitialized();
        when(tab.getUserDataHost()).thenReturn(mUserDataHost);
        return tab;
    }

    private TabModelObserver getTabModelSelectorTabModelObserverFromCaptor() {
        // Index 1 captured the TabModelSelectorTabObserver.
        return mTabModelObserverCaptor.getAllValues().get(0);
    }

    @Test
    public void testOnControlsOffsetChanged() {
        final int offset = 10;
        final int height = 150;
        doReturn(offset).when(mBrowserControlsStateProvider).getContentOffset();
        doReturn(height).when(mBrowserControlsStateProvider).getTopControlsHeight();

        mBrowserControlsStateProviderObserverCaptor
                .getValue()
                .onControlsOffsetChanged(0, 0, false, 0, 0, false, true, false);
        assertEquals(offset, (int) mModel.get(LayoutTab.CONTENT_OFFSET_Y));
        mModel.set(LayoutTab.CONTENT_OFFSET_Y, 0);

        mBrowserControlsStateProviderObserverCaptor
                .getValue()
                .onControlsOffsetChanged(0, 0, false, 0, 0, false, false, true);
        assertEquals(offset, (int) mModel.get(LayoutTab.CONTENT_OFFSET_Y));
        mModel.set(LayoutTab.CONTENT_OFFSET_Y, 0);

        mBrowserControlsStateProviderObserverCaptor
                .getValue()
                .onControlsOffsetChanged(0, 0, false, 0, 0, false, false, false);
        assertEquals(height, (int) mModel.get(LayoutTab.CONTENT_OFFSET_Y));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CONTROLS_IN_BROWSER)
    public void testOnControlsOffsetChanged_controlsInBrowser_requestNewFrameUsesTopHeight() {
        final int offset = 10;
        final int height = 150;
        doReturn(offset).when(mBrowserControlsStateProvider).getContentOffset();
        doReturn(height).when(mBrowserControlsStateProvider).getTopControlsHeight();

        // The content OffsetTag applies the controls offset, so the browser must not apply it too.
        mBrowserControlsStateProviderObserverCaptor
                .getValue()
                .onControlsOffsetChanged(0, 0, false, 0, 0, false, true, false);
        assertEquals(height, (int) mModel.get(LayoutTab.CONTENT_OFFSET_Y));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CONTROLS_IN_BROWSER)
    public void testOnControlsOffsetChanged_controlsInBrowser_visibilityForcedUsesContentOffset() {
        final int offset = 10;
        final int height = 150;
        doReturn(offset).when(mBrowserControlsStateProvider).getContentOffset();
        doReturn(height).when(mBrowserControlsStateProvider).getTopControlsHeight();

        // Forced visibility removes the OffsetTags, so the browser positions the content.
        mBrowserControlsStateProviderObserverCaptor
                .getValue()
                .onControlsOffsetChanged(0, 0, false, 0, 0, false, false, true);
        assertEquals(offset, (int) mModel.get(LayoutTab.CONTENT_OFFSET_Y));
        mModel.set(LayoutTab.CONTENT_OFFSET_Y, 0);

        mBrowserControlsStateProviderObserverCaptor
                .getValue()
                .onControlsOffsetChanged(0, 0, false, 0, 0, false, true, true);
        assertEquals(offset, (int) mModel.get(LayoutTab.CONTENT_OFFSET_Y));
    }

    @Test
    public void testAnimatedPositionChange_setsContentOffsetToNewTopHeight() {
        final int height = 150;
        mModel.set(LayoutTab.CONTENT_OFFSET_Y, 0);
        doReturn(height).when(mBrowserControlsStateProvider).getTopControlsHeight();
        doReturn(true)
                .when(mBrowserControlsStateProvider)
                .shouldAnimateBrowserControlsHeightChanges();
        doReturn(false).when(mBrowserControlsStateProvider).isVisibilityForced();

        mBrowserControlsStateProviderObserverCaptor
                .getValue()
                .onControlsPositionChanged(ControlsPosition.TOP);
        assertEquals(height, (int) mModel.get(LayoutTab.CONTENT_OFFSET_Y));
    }

    @Test
    public void testNonAnimatedPositionChange_doesNotOverrideContentOffset() {
        final int contentOffset = 10;
        mModel.set(LayoutTab.CONTENT_OFFSET_Y, contentOffset);
        doReturn(150).when(mBrowserControlsStateProvider).getTopControlsHeight();

        // Not animating: offsets were already pushed by onControlsOffsetChanged.
        doReturn(false)
                .when(mBrowserControlsStateProvider)
                .shouldAnimateBrowserControlsHeightChanges();
        mBrowserControlsStateProviderObserverCaptor
                .getValue()
                .onControlsPositionChanged(ControlsPosition.TOP);
        assertEquals(contentOffset, (int) mModel.get(LayoutTab.CONTENT_OFFSET_Y));
    }

    @Test
    public void testAnimatedPositionChange_visibilityForced_doesNotOverrideContentOffset() {
        final int contentOffset = 10;
        mModel.set(LayoutTab.CONTENT_OFFSET_Y, contentOffset);
        doReturn(150).when(mBrowserControlsStateProvider).getTopControlsHeight();

        // Forced visibility: the browser applies the content offset itself.
        doReturn(true)
                .when(mBrowserControlsStateProvider)
                .shouldAnimateBrowserControlsHeightChanges();
        doReturn(true).when(mBrowserControlsStateProvider).isVisibilityForced();
        mBrowserControlsStateProviderObserverCaptor
                .getValue()
                .onControlsPositionChanged(ControlsPosition.TOP);
        assertEquals(contentOffset, (int) mModel.get(LayoutTab.CONTENT_OFFSET_Y));
    }

    @Test
    public void testTabSelection() {
        assertNotEquals(mTab2.getId(), mModel.get(LayoutTab.TAB_ID));

        getTabModelSelectorTabModelObserverFromCaptor()
                .didSelectTab(mTab2, TabSelectionType.FROM_USER, TAB1_ID);

        assertEquals(mTab2.getId(), mModel.get(LayoutTab.TAB_ID));
        assertTrue(mModel.get(LayoutTab.CAN_USE_LIVE_TEXTURE));
        verify(mTabContentManager).updateVisibleIds(eq(Collections.emptyList()), eq(TAB2_ID));
    }

    @Test
    public void testTabSelectionInactive() {
        mStaticLayout.setIsActive(false);
        assertNotEquals(mTab2.getId(), mModel.get(LayoutTab.TAB_ID));

        getTabModelSelectorTabModelObserverFromCaptor()
                .didSelectTab(mTab2, TabSelectionType.FROM_USER, TAB1_ID);

        assertEquals(mTab2.getId(), mModel.get(LayoutTab.TAB_ID));
        assertTrue(mModel.get(LayoutTab.CAN_USE_LIVE_TEXTURE));
        verify(mTabContentManager, never()).updateVisibleIds(any(), anyInt());
    }

    @Test
    public void testTabSelectionNativeTab() {
        assertNotEquals(mTab2.getId(), mModel.get(LayoutTab.TAB_ID));
        doReturn(true).when(mTab2).isNativePage();
        NativePage nativePage = mock(NativePage.class);
        doReturn(BACKGROUND_COLOR).when(nativePage).getBackgroundColor();
        doReturn(nativePage).when(mTab2).getNativePage();

        getTabModelSelectorTabModelObserverFromCaptor()
                .didSelectTab(mTab2, TabSelectionType.FROM_USER, TAB1_ID);

        assertEquals(mTab2.getId(), mModel.get(LayoutTab.TAB_ID));
        assertFalse(mModel.get(LayoutTab.CAN_USE_LIVE_TEXTURE));
        verify(mTabContentManager)
                .updateVisibleIds(eq(Collections.singletonList(TAB2_ID)), eq(TAB2_ID));
    }

    @Test
    public void testSetStaticTab_SyncsLiveTextureOnInactiveSelection() {
        mStaticLayout.setIsActive(false);
        getTabModelSelectorTabModelObserverFromCaptor()
                .didSelectTab(mTab2, TabSelectionType.FROM_USER, TAB1_ID);

        assertEquals(TAB2_ID, mModel.get(LayoutTab.TAB_ID));
        assertTrue(mModel.get(LayoutTab.CAN_USE_LIVE_TEXTURE));
        verify(mTabContentManager, never()).updateVisibleIds(any(), anyInt());

        doReturn(true).when(mTab2).isNativePage();
        doReturn(BACKGROUND_COLOR).when(mNativePage).getBackgroundColor();
        doReturn(mNativePage).when(mTab2).getNativePage();
        doReturn(mTab2).when(mTabModelSelector).getCurrentTab();

        mStaticLayout.setIsActive(true);
        mStaticLayout.show(0, false);

        assertFalse(mModel.get(LayoutTab.CAN_USE_LIVE_TEXTURE));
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
        assertNotEquals(TAB2_ID, mModel.get(LayoutTab.TAB_ID));

        // Index 1 is the TabObserver for mTab2.
        mTabObserverCaptor.getAllValues().get(1).onShown(mTab2, TabSelectionType.FROM_USER);
        assertEquals(TAB2_ID, mModel.get(LayoutTab.TAB_ID));
        assertTrue(mModel.get(LayoutTab.CAN_USE_LIVE_TEXTURE));

        verify(mTabContentManager).updateVisibleIds(eq(Collections.emptyList()), eq(TAB2_ID));
    }

    @Test
    public void testTabOnContentChanged() {
        // Index 0 is the TabObserver for mTab1.
        mTabObserverCaptor.getAllValues().get(0).onContentChanged(mTab1);
        assertTrue(mModel.get(LayoutTab.CAN_USE_LIVE_TEXTURE));

        verify(mTabContentManager).updateVisibleIds(eq(Collections.emptyList()), eq(TAB1_ID));
    }

    @Test
    public void testTabOnUrlUpdated_NativeAndWebUiTransition() {
        // Transition active tab from regular/WebUI URL to chrome-native:// URL.
        doReturn(new GURL("chrome-native://bookmarks/")).when(mTab1).getUrl();
        mTabObserverCaptor.getValue().onUrlUpdated(mTab1);
        assertFalse(mModel.get(LayoutTab.CAN_USE_LIVE_TEXTURE));
        verify(mTabContentManager)
                .updateVisibleIds(eq(Collections.singletonList(TAB1_ID)), eq(TAB1_ID));

        reset(mTabContentManager);

        // Transition back to chrome:// WebUI URL.
        doReturn(new GURL("chrome://bookmarks/")).when(mTab1).getUrl();
        mTabObserverCaptor.getValue().onUrlUpdated(mTab1);
        assertTrue(mModel.get(LayoutTab.CAN_USE_LIVE_TEXTURE));
        verify(mTabContentManager).updateVisibleIds(eq(Collections.emptyList()), eq(TAB1_ID));
    }

    @Test
    public void testTabOnUrlUpdated_IsNativePageToggle() {
        // Toggle isNativePage() on a chrome:// URL (without changing URL scheme).
        doReturn(new GURL("chrome://bookmarks/")).when(mTab1).getUrl();
        doReturn(true).when(mTab1).isNativePage();
        NativePage nativePage = mock(NativePage.class);
        doReturn(BACKGROUND_COLOR).when(nativePage).getBackgroundColor();
        doReturn(nativePage).when(mTab1).getNativePage();
        mTabObserverCaptor.getValue().onUrlUpdated(mTab1);
        assertFalse(mModel.get(LayoutTab.CAN_USE_LIVE_TEXTURE));
        verify(mTabContentManager)
                .updateVisibleIds(eq(Collections.singletonList(TAB1_ID)), eq(TAB1_ID));

        reset(mTabContentManager);

        doReturn(false).when(mTab1).isNativePage();
        doReturn(null).when(mTab1).getNativePage();
        mTabObserverCaptor.getValue().onUrlUpdated(mTab1);
        assertTrue(mModel.get(LayoutTab.CAN_USE_LIVE_TEXTURE));
        verify(mTabContentManager).updateVisibleIds(eq(Collections.emptyList()), eq(TAB1_ID));
    }

    @Test
    public void testTabOnUrlUpdated_NoOpWhenLiveTextureUnchanged() {
        doReturn(new GURL(TAB2_URL)).when(mTab1).getUrl();
        mTabObserverCaptor.getValue().onUrlUpdated(mTab1);
        assertTrue(mModel.get(LayoutTab.CAN_USE_LIVE_TEXTURE));
        verify(mTabContentManager, never()).updateVisibleIds(any(), anyInt());
    }

    @Test
    public void testTabOnUrlUpdated_NoOpForNonActiveTab() {
        // mTab1 is active; updating mTab2's URL across scheme boundaries must not affect mModel.
        doReturn(new GURL("chrome-native://bookmarks/")).when(mTab2).getUrl();
        mTabObserverCaptor.getValue().onUrlUpdated(mTab2);
        assertTrue(mModel.get(LayoutTab.CAN_USE_LIVE_TEXTURE));
        verify(mTabContentManager, never()).updateVisibleIds(any(), anyInt());
    }

    @Test
    public void testTabOnUrlUpdated_NoOpWhenHiddenInvalidTabId() {
        mStaticLayout.doneHiding();
        assertEquals(Tab.INVALID_TAB_ID, mModel.get(LayoutTab.TAB_ID));

        doReturn(new GURL("chrome-native://bookmarks/")).when(mTab1).getUrl();
        mTabObserverCaptor.getValue().onUrlUpdated(mTab1);
        assertTrue(mModel.get(LayoutTab.CAN_USE_LIVE_TEXTURE));
        verify(mTabContentManager, never()).updateVisibleIds(any(), anyInt());
    }

    @Test
    public void testTabOnBackgroundColorChanged() {
        mModel.set(LayoutTab.BACKGROUND_COLOR, Color.WHITE);

        // Index 0 is the TabObserver for mTab1.
        doReturn(Color.RED).when(mTab1).getBackgroundColor();
        mTabObserverCaptor.getAllValues().get(0).onBackgroundColorChanged(mTab1, Color.RED);

        assertEquals(Color.RED, mModel.get(LayoutTab.BACKGROUND_COLOR));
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
        assertEquals(tagsInfo.getContentOffsetTag(), mModel.get(LayoutTab.CONTENT_OFFSET_TAG));
        assertEquals(0, (int) mModel.get(LayoutTab.CONTENT_OFFSET_Y));

        tagsInfo = new BrowserControlsOffsetTagsInfo();
        mBrowserControlsStateProviderObserverCaptor
                .getValue()
                .onOffsetTagsInfoChanged(null, tagsInfo, 0, true);
        assertEquals(tagsInfo.getContentOffsetTag(), mModel.get(LayoutTab.CONTENT_OFFSET_TAG));
        assertEquals(offset, (int) mModel.get(LayoutTab.CONTENT_OFFSET_Y));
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
                (int) mModel.get(LayoutTab.CONTENT_OFFSET_Y));
        assertEquals(
                "Content offset tag should be updated.",
                tagsInfo.getContentOffsetTag(),
                mModel.get(LayoutTab.CONTENT_OFFSET_TAG));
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
                (int) mModel.get(LayoutTab.CONTENT_OFFSET_Y));
        assertNull(
                "Content offset tag should not be updated.",
                mModel.get(LayoutTab.CONTENT_OFFSET_TAG));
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
                (int) mModel.get(LayoutTab.CONTENT_OFFSET_Y));
        assertEquals(
                "Content offset tag should be updated.",
                tagsInfo.getContentOffsetTag(),
                mModel.get(LayoutTab.CONTENT_OFFSET_TAG));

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
                (int) mModel.get(LayoutTab.CONTENT_OFFSET_Y));
        assertEquals(
                "Content offset tag should not be updated.",
                null,
                mModel.get(LayoutTab.CONTENT_OFFSET_TAG));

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
                (int) mModel.get(LayoutTab.CONTENT_OFFSET_Y));
        assertEquals(
                "Content offset tag should be updated.",
                tagsInfo.getContentOffsetTag(),
                mModel.get(LayoutTab.CONTENT_OFFSET_TAG));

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
                mModel.get(LayoutTab.CONTENT_OFFSET_X),
                0);
    }

    @Test
    public void testBackgroundColorResetOnDoneHidingAndTabRemoval() {
        mModel.set(LayoutTab.BACKGROUND_COLOR, Color.WHITE);

        mStaticLayout.doneHiding();
        assertEquals(Tab.INVALID_TAB_ID, mModel.get(LayoutTab.TAB_ID));
        assertEquals(Color.TRANSPARENT, mModel.get(LayoutTab.BACKGROUND_COLOR));

        // Reset via onDestroyed.
        mStaticLayout.show(0, false);
        assertEquals(BACKGROUND_COLOR, mModel.get(LayoutTab.BACKGROUND_COLOR));
        mTabObserverCaptor.getAllValues().get(0).onDestroyed(mTab1);
        assertEquals(Tab.INVALID_TAB_ID, mModel.get(LayoutTab.TAB_ID));
        assertEquals(Color.TRANSPARENT, mModel.get(LayoutTab.BACKGROUND_COLOR));

        // Reset via onTabUnregistered.
        mStaticLayout.show(0, false);
        assertEquals(BACKGROUND_COLOR, mModel.get(LayoutTab.BACKGROUND_COLOR));
        ShadowLooper.idleMainLooper();
        mTabModelObserverCaptor.getAllValues().get(1).tabRemoved(mTab1);
        assertEquals(Tab.INVALID_TAB_ID, mModel.get(LayoutTab.TAB_ID));
        assertEquals(Color.TRANSPARENT, mModel.get(LayoutTab.BACKGROUND_COLOR));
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
