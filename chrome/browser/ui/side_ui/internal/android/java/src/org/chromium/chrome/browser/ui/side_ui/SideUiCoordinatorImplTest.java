// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.ui.side_ui;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotEquals;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertThrows;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.clearInvocations;
import static org.mockito.Mockito.doReturn;
import static org.mockito.Mockito.lenient;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.verify;

import static org.chromium.chrome.browser.ui.side_ui.SideUiCoordinator.MIN_WEB_CONTENTS_WIDTH_DP;

import android.app.Activity;
import android.content.res.Configuration;
import android.util.Size;
import android.view.View;
import android.view.ViewGroup;
import android.view.ViewGroup.LayoutParams;
import android.view.ViewGroup.MarginLayoutParams;
import android.view.ViewStub;
import android.widget.FrameLayout;

import androidx.annotation.Px;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.Captor;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.Robolectric;
import org.robolectric.RuntimeEnvironment;
import org.robolectric.annotation.Config;

import org.chromium.base.supplier.OneshotSupplierImpl;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.RobolectricUtil;
import org.chromium.cc.input.BrowserControlsState;
import org.chromium.chrome.browser.browser_controls.BrowserControlsVisibilityManager;
import org.chromium.chrome.browser.browser_controls.TopControlsStacker;
import org.chromium.chrome.browser.browser_controls.TopControlsStacker.TopControlType;
import org.chromium.chrome.browser.fullscreen.FullscreenManager;
import org.chromium.chrome.browser.layouts.LayoutStateProvider;
import org.chromium.chrome.browser.layouts.LayoutStateProvider.LayoutStateObserver;
import org.chromium.chrome.browser.layouts.LayoutType;
import org.chromium.chrome.browser.lifecycle.ActivityLifecycleDispatcher;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;
import org.chromium.chrome.browser.ui.side_ui.SideUiCoordinator.AnchorSide;
import org.chromium.chrome.browser.ui.side_ui.SideUiCoordinator.HeightType;
import org.chromium.chrome.browser.ui.side_ui.SideUiCoordinator.SideUiId;
import org.chromium.chrome.browser.ui.side_ui.SideUiCoordinator.SideUiShowability;
import org.chromium.chrome.browser.ui.side_ui.SideUiCoordinator.SideUiSpecs;
import org.chromium.chrome.browser.ui.side_ui.SideUiCoordinator.UiUpdateRequest;
import org.chromium.chrome.browser.ui.side_ui.SideUiCoordinator.UiUpdateRequest.UpdateReason;
import org.chromium.ui.base.TestActivity;
import org.chromium.ui.base.ViewUtils;

import java.util.Set;

/** Unit tests for {@link SideUiCoordinatorImpl}. */
@RunWith(BaseRobolectricTestRunner.class)
@Config(qualifiers = "w1920dp-h1080dp-mdpi" /* windowWidth = 1920dp; 1920dp = 1920px (mdpi) */)
public class SideUiCoordinatorImplTest {

    /** Window size in this test; it must match {@code @Config}. */
    private static final Size WINDOW_SIZE_PX = new Size(1920, 1080);

    private static final int HEIGHT_TO_TABSTRIP_BOTTOM = 100;

    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private ActivityLifecycleDispatcher mActivityLifecycleDispatcher;
    @Mock private BrowserControlsVisibilityManager mBrowserControlsVisibilityManager;
    private final TestBrowserControlsVisibilityDelegate mBrowserControlsVisibilityDelegate =
            new TestBrowserControlsVisibilityDelegate();
    @Mock private FullscreenManager mFullscreenManager;
    @Mock private LayoutStateProvider mLayoutStateProvider;
    @Mock private TopControlsStacker mTopControlsStacker;
    @Mock private SideUiObserver mSideUiObserver;
    @Mock private TabModelSelector mTabModelSelector;
    @Mock private Tab mTab;

    @Captor private ArgumentCaptor<LayoutStateObserver> mLayoutStateObserverCaptor;

    private final OneshotSupplierImpl<LayoutStateProvider> mLayoutStateProviderSupplier =
            new OneshotSupplierImpl<>();

    private Activity mTestActivity;
    private ViewGroup mLeftAnchorContainer;
    private ViewGroup mRightAnchorContainer;
    private FrameLayout mResizeHandleContainer;
    private View mSideUiContainerView;
    private SideUiCoordinatorImpl mCoordinator;

    @Before
    public void setUp() {
        mTestActivity = Robolectric.buildActivity(TestActivity.class).setup().get();
        doReturn(mTab).when(mTabModelSelector).getCurrentTab();

        // Set up the parent View of side UI anchor containers.
        FrameLayout anchorContainerParent = new FrameLayout(mTestActivity);
        mTestActivity.addContentView(
                anchorContainerParent,
                new LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.MATCH_PARENT));

        // Set up anchor and resize handle container stubs.
        ViewStub leftAnchorContainerStub =
                new ViewStub(mTestActivity, R.layout.side_ui_anchor_container);
        ViewStub rightAnchorContainerStub =
                new ViewStub(mTestActivity, R.layout.side_ui_anchor_container);
        ViewStub resizeHandleContainerStub = new ViewStub(mTestActivity);
        anchorContainerParent.addView(
                leftAnchorContainerStub,
                new LayoutParams(LayoutParams.WRAP_CONTENT, LayoutParams.MATCH_PARENT));
        anchorContainerParent.addView(
                rightAnchorContainerStub,
                new LayoutParams(LayoutParams.WRAP_CONTENT, LayoutParams.MATCH_PARENT));
        anchorContainerParent.addView(
                resizeHandleContainerStub,
                new LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.MATCH_PARENT));

        // Set up browser controls classes.
        doReturn(mBrowserControlsVisibilityDelegate)
                .when(mBrowserControlsVisibilityManager)
                .getBrowserVisibilityDelegate();
        doReturn(HEIGHT_TO_TABSTRIP_BOTTOM)
                .when(mTopControlsStacker)
                .getHeightFromLayerBottomToTop(TopControlType.TABSTRIP);

        // Initialize the SideUiCoordinator under test.
        mCoordinator =
                new SideUiCoordinatorImpl(
                        mTestActivity,
                        mActivityLifecycleDispatcher,
                        mLayoutStateProviderSupplier,
                        mBrowserControlsVisibilityManager,
                        mFullscreenManager,
                        mTopControlsStacker,
                        anchorContainerParent,
                        leftAnchorContainerStub,
                        rightAnchorContainerStub,
                        resizeHandleContainerStub,
                        mTabModelSelector);
        mLeftAnchorContainer = (ViewGroup) anchorContainerParent.getChildAt(0);
        mRightAnchorContainer = (ViewGroup) anchorContainerParent.getChildAt(1);
        mResizeHandleContainer = (FrameLayout) anchorContainerParent.getChildAt(2);

        // Initialize the SideUiContainer View.
        mSideUiContainerView = new View(mTestActivity);

        // Make sure the measure pass and the layout pass are completed before running tests.
        RobolectricUtil.runAllBackgroundAndUi();

        // mAnchorContainerParent should have the size specified in @Config.
        assertEquals(WINDOW_SIZE_PX.getWidth(), anchorContainerParent.getWidth());
        assertEquals(WINDOW_SIZE_PX.getHeight(), anchorContainerParent.getHeight());
    }

    @Test
    public void testConstructor_RegisterListeners() {
        // The constructor is invoked in setUp().

        verify(mActivityLifecycleDispatcher).register(mCoordinator);
        verify(mFullscreenManager).addObserver(mCoordinator);
    }

    @Test
    public void testDestroy_UnregisterListeners() {
        mLayoutStateProviderSupplier.set(mLayoutStateProvider);
        RobolectricUtil.runAllBackgroundAndUi();
        mCoordinator.destroy();

        verify(mActivityLifecycleDispatcher).unregister(mCoordinator);
        verify(mFullscreenManager).removeObserver(mCoordinator);
        verify(mLayoutStateProvider).removeObserver(any());
    }

    @Test
    public void testCommitNewSideUiSpecs_SidePanelPositiveTopMarginCheck() {
        doReturn(0)
                .when(mTopControlsStacker)
                .getHeightFromLayerBottomToTop(TopControlType.TABSTRIP);

        var sideUiContainer =
                new TestSideUiContainer(
                        mCoordinator, mSideUiContainerView, SideUiId.SIDE_PANEL, AnchorSide.RIGHT);
        sideUiContainer.mHeightType = HeightType.TOOLBAR;
        mCoordinator.registerSideUiContainer(sideUiContainer);

        UiUpdateRequest request =
                new UiUpdateRequest(
                        sideUiContainer.getSideUiId(),
                        /* suppressAnimations= */ true,
                        UpdateReason.SIDE_UI_REQUEST);
        assertThrows(IllegalStateException.class, () -> mCoordinator.updateUi(request));
    }

    @Test
    public void testRegisterSideUiContainer() {
        var sideUiContainer =
                new TestSideUiContainer(
                        mCoordinator, mSideUiContainerView, SideUiId.SIDE_PANEL, AnchorSide.RIGHT);
        mCoordinator.registerSideUiContainer(sideUiContainer);
        assertEquals(
                "Unexpected registered SideUiContainer.",
                mCoordinator.getSideUiContainerById(sideUiContainer.getSideUiId()),
                sideUiContainer);

        mCoordinator.unregisterSideUiContainer(sideUiContainer);
        assertNull(
                "Registered SideUiContainer expected to be null.",
                mCoordinator.getSideUiContainerById(sideUiContainer.getSideUiId()));
    }

    @Test
    public void testUnregisterSideUiContainer_DuringTransition_EndsTransition() {
        // Arrange: Register and show a SideUiContainer.
        var sideUiContainer =
                new TestSideUiContainer(
                        mCoordinator, mSideUiContainerView, SideUiId.SIDE_PANEL, AnchorSide.RIGHT);
        mCoordinator.registerSideUiContainer(sideUiContainer);
        mCoordinator.updateUi(
                new UiUpdateRequest(
                        sideUiContainer.getSideUiId(),
                        /* suppressAnimations= */ true,
                        UpdateReason.SIDE_UI_REQUEST));
        assertEquals(mRightAnchorContainer, mSideUiContainerView.getParent());

        mCoordinator.addObserver(mSideUiObserver);
        clearInvocations(mSideUiObserver);

        // Arrange: Start an animated close transition and leave it in progress.
        sideUiContainer.mHasContentForTabMap.put(mTab, false);
        mCoordinator.updateUi(
                new UiUpdateRequest(
                        sideUiContainer.getSideUiId(),
                        /* suppressAnimations= */ false,
                        UpdateReason.SIDE_UI_REQUEST));
        verify(mSideUiObserver).onSideUiSpecsChangeStarted(any(), any());
        int numUpdatesCompletedBeforeUnregister = sideUiContainer.mNumOnUiUpdateCompletedReceived;

        // Act: Unregister the SideUiContainer while the transition is still in progress, then let
        // any still-pending transition work run to completion.
        mCoordinator.unregisterSideUiContainer(sideUiContainer);
        RobolectricUtil.runAllBackgroundAndUi();

        // Assert: The transition was ended while the container was still registered, so the
        // transition end callback resolved it instead of throwing a NPE. See crbug.com/557655584.
        verify(mSideUiObserver).onSideUiSpecsChangeCompleted(any(), any());
        assertEquals(
                numUpdatesCompletedBeforeUnregister + 1,
                sideUiContainer.mNumOnUiUpdateCompletedReceived);

        // Assert: The container is no longer registered.
        assertNull(mCoordinator.getSideUiContainerById(sideUiContainer.getSideUiId()));
    }

    @Test
    public void testDestroy_DuringTransition_EndsTransition() {
        // Arrange: Register and show a SideUiContainer.
        var sideUiContainer =
                new TestSideUiContainer(
                        mCoordinator, mSideUiContainerView, SideUiId.SIDE_PANEL, AnchorSide.RIGHT);
        mCoordinator.registerSideUiContainer(sideUiContainer);
        mCoordinator.updateUi(
                new UiUpdateRequest(
                        sideUiContainer.getSideUiId(),
                        /* suppressAnimations= */ true,
                        UpdateReason.SIDE_UI_REQUEST));
        assertEquals(mRightAnchorContainer, mSideUiContainerView.getParent());

        mCoordinator.addObserver(mSideUiObserver);
        clearInvocations(mSideUiObserver);

        // Arrange: Start an animated close transition and leave it in progress.
        sideUiContainer.mHasContentForTabMap.put(mTab, false);
        mCoordinator.updateUi(
                new UiUpdateRequest(
                        sideUiContainer.getSideUiId(),
                        /* suppressAnimations= */ false,
                        UpdateReason.SIDE_UI_REQUEST));
        verify(mSideUiObserver).onSideUiSpecsChangeStarted(any(), any());
        int numUpdatesCompletedBeforeDestroy = sideUiContainer.mNumOnUiUpdateCompletedReceived;

        // Act: Destroy the coordinator while the transition is still in progress, then let any
        // still-pending transition work run to completion. Note that destroy() clears the
        // registered containers directly rather than going through unregisterSideUiContainer().
        mCoordinator.destroy();
        RobolectricUtil.runAllBackgroundAndUi();

        // Assert: The transition was ended before the registered containers were cleared, so the
        // transition end callback resolved the container instead of throwing a NPE. See
        // crbug.com/557655584.
        verify(mSideUiObserver).onSideUiSpecsChangeCompleted(any(), any());
        assertEquals(
                numUpdatesCompletedBeforeDestroy + 1,
                sideUiContainer.mNumOnUiUpdateCompletedReceived);
    }

    @Test
    public void testUpdateUi_AnchorSideIsLeft() {
        var sideUiContainer =
                new TestSideUiContainer(
                        mCoordinator, mSideUiContainerView, SideUiId.SIDE_PANEL, AnchorSide.LEFT);
        mCoordinator.registerSideUiContainer(sideUiContainer);
        mCoordinator.addObserver(mSideUiObserver);
        clearInvocations(mSideUiObserver);

        mCoordinator.updateUi(
                new UiUpdateRequest(
                        sideUiContainer.getSideUiId(),
                        /* suppressAnimations= */ true,
                        UpdateReason.SIDE_UI_REQUEST));

        // Verify observers notified.
        @Px
        int expectedLeftSideUiWidth = ViewUtils.dpToPx(mTestActivity, sideUiContainer.mMaxWidthDp);
        SideUiSpecs expectedSideUiSpecs = new SideUiSpecs(expectedLeftSideUiWidth, 0);
        verify(mSideUiObserver).onSideUiSpecsChangeStarted(eq(expectedSideUiSpecs), any());
        verify(mSideUiObserver).onSideUiSpecsChangeCompleted(eq(expectedSideUiSpecs), any());

        // Verify view attached to left container.
        assertEquals(mLeftAnchorContainer, mSideUiContainerView.getParent());
        assertEquals(expectedLeftSideUiWidth, mSideUiContainerView.getWidth());
    }

    @Test
    public void testUpdateUi_AnchorSideIsRight() {
        var sideUiContainer =
                new TestSideUiContainer(
                        mCoordinator, mSideUiContainerView, SideUiId.SIDE_PANEL, AnchorSide.RIGHT);
        mCoordinator.registerSideUiContainer(sideUiContainer);
        mCoordinator.addObserver(mSideUiObserver);
        clearInvocations(mSideUiObserver);

        mCoordinator.updateUi(
                new UiUpdateRequest(
                        sideUiContainer.getSideUiId(),
                        /* suppressAnimations= */ true,
                        UpdateReason.SIDE_UI_REQUEST));

        // Verify observers notified.
        @Px
        int expectedRightSideUiWidth = ViewUtils.dpToPx(mTestActivity, sideUiContainer.mMaxWidthDp);
        SideUiSpecs expectedSideUiSpecs = new SideUiSpecs(0, expectedRightSideUiWidth);
        verify(mSideUiObserver).onSideUiSpecsChangeStarted(eq(expectedSideUiSpecs), any());
        verify(mSideUiObserver).onSideUiSpecsChangeCompleted(eq(expectedSideUiSpecs), any());

        // Verify view attached to right container.
        assertEquals(mRightAnchorContainer, mSideUiContainerView.getParent());
        assertEquals(expectedRightSideUiWidth, mSideUiContainerView.getWidth());
    }

    @Test
    public void testUpdateUi_OverlayingContainerKeepsReservedWidth() {
        var sideUiContainer =
                new TestSideUiContainer(
                        mCoordinator,
                        mSideUiContainerView,
                        SideUiId.VERTICAL_TABS,
                        AnchorSide.LEFT);
        @Px int overlayWidth = ViewUtils.dpToPx(mTestActivity, 100);
        sideUiContainer.mOverlayWidth = overlayWidth;
        mCoordinator.registerSideUiContainer(sideUiContainer);
        mCoordinator.addObserver(mSideUiObserver);
        clearInvocations(mSideUiObserver);

        mCoordinator.updateUi(
                new UiUpdateRequest(
                        sideUiContainer.getSideUiId(),
                        /* suppressAnimations= */ true,
                        UpdateReason.SIDE_UI_REQUEST));

        @Px int reservedWidth = ViewUtils.dpToPx(mTestActivity, sideUiContainer.mMaxWidthDp);
        // Observers are only told about the reserved width, so the web contents and the toolbar
        // stay where they are while the container paints over them.
        ArgumentCaptor<SideUiSpecs> specsCaptor = ArgumentCaptor.forClass(SideUiSpecs.class);
        verify(mSideUiObserver).onSideUiSpecsChangeStarted(specsCaptor.capture(), any());
        verify(mSideUiObserver).onSideUiSpecsChangeCompleted(eq(specsCaptor.getValue()), any());
        assertEquals(reservedWidth, specsCaptor.getValue().getReservedWidth(AnchorSide.LEFT));
        assertEquals(
                reservedWidth + overlayWidth,
                specsCaptor.getValue().getRenderedWidth(AnchorSide.LEFT));

        // Only the container's View grows.
        assertEquals(reservedWidth + overlayWidth, mSideUiContainerView.getWidth());

        // The overlay must not leak into the current specs, otherwise the next update would diff
        // against it and move the web contents.
        assertEquals(
                reservedWidth,
                mCoordinator.getCurrentSideUiSpecs().getReservedWidth(AnchorSide.LEFT));
        assertEquals(
                reservedWidth + overlayWidth,
                mCoordinator.getCurrentSideUiSpecs().getRenderedWidth(AnchorSide.LEFT));

        // Dropping the overlay leaves the reserved width untouched.
        clearInvocations(mSideUiObserver);
        sideUiContainer.mOverlayWidth = 0;
        mCoordinator.updateUi(
                new UiUpdateRequest(
                        sideUiContainer.getSideUiId(),
                        /* suppressAnimations= */ true,
                        UpdateReason.SIDE_UI_REQUEST));

        verify(mSideUiObserver).onSideUiSpecsChangeStarted(specsCaptor.capture(), any());
        verify(mSideUiObserver).onSideUiSpecsChangeCompleted(eq(specsCaptor.getValue()), any());
        assertEquals(reservedWidth, specsCaptor.getValue().getReservedWidth(AnchorSide.LEFT));
        assertEquals(reservedWidth, specsCaptor.getValue().getRenderedWidth(AnchorSide.LEFT));
        assertEquals(reservedWidth, mSideUiContainerView.getWidth());
    }

    @Test
    public void testUpdateUi_ReservedWidthOnlyChangeIsCommitted() {
        var sideUiContainer =
                new TestSideUiContainer(
                        mCoordinator,
                        mSideUiContainerView,
                        SideUiId.VERTICAL_TABS,
                        AnchorSide.LEFT);
        int overlayWidthDp = 100;
        sideUiContainer.mOverlayWidth = ViewUtils.dpToPx(mTestActivity, overlayWidthDp);
        mCoordinator.registerSideUiContainer(sideUiContainer);
        mCoordinator.updateUi(
                new UiUpdateRequest(
                        sideUiContainer.getSideUiId(),
                        /* suppressAnimations= */ true,
                        UpdateReason.SIDE_UI_REQUEST));

        // The container now reserves everything it renders, e.g. when a hover-expanded vertical tab
        // rail is pinned. The rendered width doesn't change, so the update is only observable
        // through the reserved width and must still be committed.
        mCoordinator.addObserver(mSideUiObserver);
        clearInvocations(mSideUiObserver);
        sideUiContainer.mMaxWidthDp += overlayWidthDp;
        sideUiContainer.mOverlayWidth = 0;
        mCoordinator.updateUi(
                new UiUpdateRequest(
                        sideUiContainer.getSideUiId(),
                        /* suppressAnimations= */ true,
                        UpdateReason.SIDE_UI_REQUEST));

        @Px int pinnedWidth = ViewUtils.dpToPx(mTestActivity, sideUiContainer.mMaxWidthDp);
        ArgumentCaptor<SideUiSpecs> specsCaptor = ArgumentCaptor.forClass(SideUiSpecs.class);
        verify(mSideUiObserver).onSideUiSpecsChangeStarted(specsCaptor.capture(), any());
        verify(mSideUiObserver).onSideUiSpecsChangeCompleted(eq(specsCaptor.getValue()), any());
        assertEquals(pinnedWidth, specsCaptor.getValue().getReservedWidth(AnchorSide.LEFT));
        assertEquals(pinnedWidth, specsCaptor.getValue().getRenderedWidth(AnchorSide.LEFT));
        assertEquals(pinnedWidth, mSideUiContainerView.getWidth());
    }

    @Test
    public void testUpdateUi_twoSideUiContainers() {
        int windowWidthDp = ViewUtils.pxToDp(mTestActivity, WINDOW_SIZE_PX.getWidth());

        // Arrange: Register the right SideUiContainer.
        // Note that the container's max & min widths ensure the window will only have enough space
        // for this container.
        View rightUiContainerView = new FrameLayout(mTestActivity);
        var rightUiContainer =
                new TestSideUiContainer(
                        mCoordinator,
                        rightUiContainerView,
                        SideUiId.SIDE_UI_FOR_TESTING_LOW_PRIORITY,
                        AnchorSide.RIGHT);
        rightUiContainer.mMinWidthDp = windowWidthDp - SideUiCoordinator.MIN_WEB_CONTENTS_WIDTH_DP;
        rightUiContainer.mMaxWidthDp = rightUiContainer.mMinWidthDp;
        @Px
        int expectedRightSideUiWidth =
                ViewUtils.dpToPx(mTestActivity, rightUiContainer.mMaxWidthDp);
        mCoordinator.registerSideUiContainer(rightUiContainer);

        // Arrange: Register the left SideUiContainer.
        // Note that the container's max & min widths ensure the window will only have enough space
        // for this container.
        View leftUiContainerView = new FrameLayout(mTestActivity);
        var leftUiContainer =
                new TestSideUiContainer(
                        mCoordinator,
                        leftUiContainerView,
                        SideUiId.SIDE_UI_FOR_TESTING_HIGH_PRIORITY,
                        AnchorSide.LEFT);
        leftUiContainer.mMinWidthDp = windowWidthDp - SideUiCoordinator.MIN_WEB_CONTENTS_WIDTH_DP;
        leftUiContainer.mMaxWidthDp = leftUiContainer.mMinWidthDp;
        @Px
        int expectedLeftSideUiWidth = ViewUtils.dpToPx(mTestActivity, leftUiContainer.mMaxWidthDp);
        mCoordinator.registerSideUiContainer(leftUiContainer);

        // Arrange: Add an observer.
        mCoordinator.addObserver(mSideUiObserver);

        // Act: Show only the right SideUiContainer.
        rightUiContainer.mHasContentForTabMap.put(mTab, true);
        leftUiContainer.mHasContentForTabMap.put(mTab, false);
        clearInvocations(mSideUiObserver);
        mCoordinator.updateUi(
                new UiUpdateRequest(
                        rightUiContainer.getSideUiId(),
                        /* suppressAnimations= */ true,
                        UpdateReason.SIDE_UI_REQUEST));

        // Assert: The right SideUiContainer is shown.
        SideUiSpecs expectedSideUiSpecs = new SideUiSpecs(0, expectedRightSideUiWidth);
        SideUiSpecs currentSideUiSpecs = mCoordinator.getCurrentSideUiSpecs();
        assertEquals(expectedSideUiSpecs, currentSideUiSpecs);
        assertEquals(expectedRightSideUiWidth, rightUiContainerView.getLayoutParams().width);

        // Assert: Neither container will receive auto-close/auto-restore notifications.
        assertEquals(0, rightUiContainer.mNumOnWillAutoCloseReceived);
        assertEquals(0, rightUiContainer.mNumOnWillAutoRestoreReceived);
        assertEquals(0, leftUiContainer.mNumOnWillAutoCloseReceived);
        assertEquals(0, leftUiContainer.mNumOnWillAutoRestoreReceived);

        // Assert: Only the right container should receive onUiUpdateCompleted notification.
        assertEquals(1, rightUiContainer.mNumOnUiUpdateCompletedReceived);
        assertEquals(Integer.valueOf(0), rightUiContainer.mLastOldReservedWidthOnUpdateCompleted);
        assertEquals(
                Integer.valueOf(expectedRightSideUiWidth),
                rightUiContainer.mLastNewReservedWidthOnUpdateCompleted);
        assertEquals(0, leftUiContainer.mNumOnUiUpdateCompletedReceived);

        // Assert: The observer is notified with both containers being showable.
        //
        // The right SideUiContainer is currently visible, so it's definitely showable.
        // The left SideUiContainer isn't visible, but it has higher priority. If it needs to be
        // shown, it will force the right SideUiContainer to be hidden. So the left SideUiContainer
        // is also showable.
        ArgumentCaptor<SideUiShowability> showabilityCaptor =
                ArgumentCaptor.forClass(SideUiShowability.class);
        verify(mSideUiObserver).onShowableSideUisUpdated(showabilityCaptor.capture());
        assertEquals(
                Set.of(
                        SideUiId.SIDE_UI_FOR_TESTING_HIGH_PRIORITY,
                        SideUiId.SIDE_UI_FOR_TESTING_LOW_PRIORITY),
                showabilityCaptor.getValue().mShowableSideUiIds);
        assertTrue(showabilityCaptor.getValue().mUnshowableSideUiIds.isEmpty());

        // Act: Attempt to show both SideUiContainers.
        rightUiContainer.mHasContentForTabMap.put(mTab, true);
        leftUiContainer.mHasContentForTabMap.put(mTab, true);
        clearInvocations(mSideUiObserver);
        mCoordinator.updateUi(
                new UiUpdateRequest(
                        leftUiContainer.getSideUiId(),
                        /* suppressAnimations= */ true,
                        UpdateReason.SIDE_UI_REQUEST));

        // Assert: The left SideUiContainer is shown, but the right container is hidden.
        expectedSideUiSpecs = new SideUiSpecs(expectedLeftSideUiWidth, 0);
        currentSideUiSpecs = mCoordinator.getCurrentSideUiSpecs();
        assertEquals(expectedSideUiSpecs, currentSideUiSpecs);
        assertEquals(expectedLeftSideUiWidth, leftUiContainerView.getLayoutParams().width);
        assertEquals(0, rightUiContainerView.getLayoutParams().width);

        // Assert: The right SideUiContainer should receive the auto-close notification.
        assertEquals(1, rightUiContainer.mNumOnWillAutoCloseReceived);
        assertEquals(false, rightUiContainer.mLastIsShowableOnWillAutoClose);
        assertEquals(0, rightUiContainer.mNumOnWillAutoRestoreReceived);
        assertEquals(0, leftUiContainer.mNumOnWillAutoCloseReceived);
        assertEquals(0, leftUiContainer.mNumOnWillAutoRestoreReceived);

        // Assert: Both containers should receive onUiUpdateCompleted notification.
        assertEquals(2, rightUiContainer.mNumOnUiUpdateCompletedReceived);
        assertEquals(
                Integer.valueOf(expectedRightSideUiWidth),
                rightUiContainer.mLastOldReservedWidthOnUpdateCompleted);
        assertEquals(Integer.valueOf(0), rightUiContainer.mLastNewReservedWidthOnUpdateCompleted);
        assertEquals(1, leftUiContainer.mNumOnUiUpdateCompletedReceived);
        assertEquals(Integer.valueOf(0), leftUiContainer.mLastOldReservedWidthOnUpdateCompleted);
        assertEquals(
                Integer.valueOf(expectedLeftSideUiWidth),
                leftUiContainer.mLastNewReservedWidthOnUpdateCompleted);

        // Assert: The observer is notified that the right (low-priority) container is no longer
        // showable.
        verify(mSideUiObserver).onShowableSideUisUpdated(showabilityCaptor.capture());
        assertEquals(
                Set.of(SideUiId.SIDE_UI_FOR_TESTING_HIGH_PRIORITY),
                showabilityCaptor.getValue().mShowableSideUiIds);
        assertEquals(
                Set.of(SideUiId.SIDE_UI_FOR_TESTING_LOW_PRIORITY),
                showabilityCaptor.getValue().mUnshowableSideUiIds);

        // Act: Close the left container.
        leftUiContainer.mHasContentForTabMap.put(mTab, false);
        clearInvocations(mSideUiObserver);
        mCoordinator.updateUi(
                new UiUpdateRequest(
                        leftUiContainer.getSideUiId(),
                        /* suppressAnimations= */ true,
                        UpdateReason.SIDE_UI_REQUEST));

        // Assert: The left SideUiContainer is hidden, and the right container is auto-restored.
        expectedSideUiSpecs = new SideUiSpecs(0, expectedRightSideUiWidth);
        currentSideUiSpecs = mCoordinator.getCurrentSideUiSpecs();
        assertEquals(expectedSideUiSpecs, currentSideUiSpecs);
        assertEquals(0, leftUiContainerView.getLayoutParams().width);
        assertEquals(expectedRightSideUiWidth, rightUiContainerView.getLayoutParams().width);

        // Assert: The right SideUiContainer should receive the auto-restore notification.
        assertEquals(1, rightUiContainer.mNumOnWillAutoCloseReceived);
        assertEquals(1, rightUiContainer.mNumOnWillAutoRestoreReceived);
        assertEquals(0, leftUiContainer.mNumOnWillAutoCloseReceived);
        assertEquals(0, leftUiContainer.mNumOnWillAutoRestoreReceived);

        // Assert: Both containers should receive onUiUpdateCompleted notification.
        assertEquals(3, rightUiContainer.mNumOnUiUpdateCompletedReceived);
        assertEquals(Integer.valueOf(0), rightUiContainer.mLastOldReservedWidthOnUpdateCompleted);
        assertEquals(
                Integer.valueOf(expectedRightSideUiWidth),
                rightUiContainer.mLastNewReservedWidthOnUpdateCompleted);
        assertEquals(2, leftUiContainer.mNumOnUiUpdateCompletedReceived);
        assertEquals(
                Integer.valueOf(expectedLeftSideUiWidth),
                leftUiContainer.mLastOldReservedWidthOnUpdateCompleted);
        assertEquals(Integer.valueOf(0), leftUiContainer.mLastNewReservedWidthOnUpdateCompleted);

        // Assert: The observer is notified that both containers are showable.
        verify(mSideUiObserver).onShowableSideUisUpdated(showabilityCaptor.capture());
        assertEquals(
                Set.of(
                        SideUiId.SIDE_UI_FOR_TESTING_HIGH_PRIORITY,
                        SideUiId.SIDE_UI_FOR_TESTING_LOW_PRIORITY),
                showabilityCaptor.getValue().mShowableSideUiIds);
        assertTrue(showabilityCaptor.getValue().mUnshowableSideUiIds.isEmpty());
    }

    @Test
    public void testUpdateUi_preventsReentrancy() {
        int windowWidthDp = ViewUtils.pxToDp(mTestActivity, WINDOW_SIZE_PX.getWidth());

        // Arrange: Register the right SideUiContainer.
        // Note that the container's max & min widths ensure the window will only have enough space
        // for this container.
        View rightUiContainerView = new FrameLayout(mTestActivity);
        var rightUiContainer =
                new TestSideUiContainer(
                        mCoordinator,
                        rightUiContainerView,
                        SideUiId.SIDE_UI_FOR_TESTING_LOW_PRIORITY,
                        AnchorSide.RIGHT);
        rightUiContainer.mMinWidthDp = windowWidthDp - SideUiCoordinator.MIN_WEB_CONTENTS_WIDTH_DP;
        rightUiContainer.mMaxWidthDp = rightUiContainer.mMinWidthDp;
        @Px
        int expectedRightSideUiWidth =
                ViewUtils.dpToPx(mTestActivity, rightUiContainer.mMaxWidthDp);
        mCoordinator.registerSideUiContainer(rightUiContainer);

        // Arrange: Register the left SideUiContainer.
        // Note that the container's max & min widths ensure the window will only have enough space
        // for this container.
        View leftUiContainerView = new FrameLayout(mTestActivity);
        var leftUiContainer =
                new TestSideUiContainer(
                        mCoordinator,
                        leftUiContainerView,
                        SideUiId.SIDE_UI_FOR_TESTING_HIGH_PRIORITY,
                        AnchorSide.LEFT);
        leftUiContainer.mMinWidthDp = windowWidthDp - SideUiCoordinator.MIN_WEB_CONTENTS_WIDTH_DP;
        leftUiContainer.mMaxWidthDp = leftUiContainer.mMinWidthDp;
        mCoordinator.registerSideUiContainer(leftUiContainer);

        // Act: Show only the right SideUiContainer.
        rightUiContainer.mHasContentForTabMap.put(mTab, true);
        leftUiContainer.mHasContentForTabMap.put(mTab, false);
        mCoordinator.updateUi(
                new UiUpdateRequest(
                        rightUiContainer.getSideUiId(),
                        /* suppressAnimations= */ true,
                        UpdateReason.SIDE_UI_REQUEST));

        // Assert: The right SideUiContainer is shown.
        SideUiSpecs expectedSideUiSpecs = new SideUiSpecs(0, expectedRightSideUiWidth);
        SideUiSpecs currentSideUiSpecs = mCoordinator.getCurrentSideUiSpecs();
        assertEquals(expectedSideUiSpecs, currentSideUiSpecs);

        // Act & Assert: Attempt to show both SideUiContainers.
        // This will cause the right SideUiContainer to auto-close.
        // The right SideUiContainer is configured to call updateUi() in onWillAutoClose(), which
        // will cause re-entrancy into updateUi().
        rightUiContainer.mRequestUiUpdateOnWillAutoClose = true;
        rightUiContainer.mHasContentForTabMap.put(mTab, true);
        leftUiContainer.mHasContentForTabMap.put(mTab, true);
        var request =
                new UiUpdateRequest(
                        leftUiContainer.getSideUiId(),
                        /* suppressAnimations= */ true,
                        UpdateReason.SIDE_UI_REQUEST);
        assertThrows(AssertionError.class, () -> mCoordinator.updateUi(request));
    }

    @Test
    public void testUpdateUi_DetachOnClose() {
        // Arrange: Register a SideUiContainer.
        var sideUiContainer =
                new TestSideUiContainer(
                        mCoordinator, mSideUiContainerView, SideUiId.SIDE_PANEL, AnchorSide.RIGHT);
        mCoordinator.registerSideUiContainer(sideUiContainer);

        // Arrange: Attach the SideUiContainer View.
        UiUpdateRequest sideUiProperties =
                new UiUpdateRequest(
                        sideUiContainer.getSideUiId(),
                        /* suppressAnimations= */ true,
                        UpdateReason.SIDE_UI_REQUEST);
        mCoordinator.updateUi(sideUiProperties);
        assertEquals(mRightAnchorContainer, mSideUiContainerView.getParent());

        // Act: Close the SideUiContainer.
        sideUiContainer.mNumOnLayoutConstraintsUpdatedCalls = 0;
        sideUiContainer.mHasContentForTabMap.put(mTab, false);
        mCoordinator.updateUi(sideUiProperties);

        // Assert: The SideUiContainer View is detached, and layout constraints are not notified
        // when the container has no content to show.
        // Note that the View's getWidth() will now return a stale width (non-zero) since it's
        // detached, but its LayoutParams.width should be 0.
        assertNull(mSideUiContainerView.getParent());
        assertEquals(0, mSideUiContainerView.getLayoutParams().width);
        assertEquals(0, sideUiContainer.mNumOnLayoutConstraintsUpdatedCalls);
    }

    @Test
    public void testUpdateUi_InvokeDetermineShowableWidth() {
        var sideUiContainer =
                new TestSideUiContainer(
                        mCoordinator, mSideUiContainerView, SideUiId.SIDE_PANEL, AnchorSide.RIGHT);
        mCoordinator.registerSideUiContainer(sideUiContainer);

        mCoordinator.updateUi(
                new UiUpdateRequest(
                        sideUiContainer.getSideUiId(),
                        /* suppressAnimations= */ true,
                        UpdateReason.SIDE_UI_REQUEST));

        // Verify SideUiContainer#determineShowableWidth() is invoked with correct parameters.
        int minWebContentsWidthPx = ViewUtils.dpToPx(mTestActivity, MIN_WEB_CONTENTS_WIDTH_DP);
        assertEquals(
                Integer.valueOf(WINDOW_SIZE_PX.getWidth() - minWebContentsWidthPx),
                sideUiContainer.mLastAvailableWidth);
        assertEquals(Integer.valueOf(WINDOW_SIZE_PX.getWidth()), sideUiContainer.mLastWindowWidth);
    }

    @Test
    public void testUpdateUi_noUiChange_doesNotCallOnUiUpdateStartingOrCompleted() {
        // Arrange: Register and show a SideUiContainer.
        var sideUiContainer =
                new TestSideUiContainer(
                        mCoordinator, mSideUiContainerView, SideUiId.SIDE_PANEL, AnchorSide.RIGHT);
        mCoordinator.registerSideUiContainer(sideUiContainer);
        mCoordinator.updateUi(
                new UiUpdateRequest(
                        sideUiContainer.getSideUiId(),
                        /* suppressAnimations= */ true,
                        UpdateReason.SIDE_UI_REQUEST));

        // Assert:
        @Px int sideUiWidth = mSideUiContainerView.getWidth();
        assertEquals(1, sideUiContainer.mNumOnUiUpdateStartingReceived);
        assertEquals(Integer.valueOf(0), sideUiContainer.mLastOldReservedWidthOnUpdateStarting);
        assertEquals(
                Integer.valueOf(sideUiWidth),
                sideUiContainer.mLastNewReservedWidthOnUpdateStarting);
        assertEquals(1, sideUiContainer.mNumOnUiUpdateCompletedReceived);
        assertEquals(Integer.valueOf(0), sideUiContainer.mLastOldReservedWidthOnUpdateCompleted);
        assertEquals(
                Integer.valueOf(sideUiWidth),
                sideUiContainer.mLastNewReservedWidthOnUpdateCompleted);

        // Act: Trigger another UI update. This update should be a no-op.
        mCoordinator.updateUi(
                new UiUpdateRequest(
                        sideUiContainer.getSideUiId(),
                        /* suppressAnimations= */ true,
                        UpdateReason.SIDE_UI_REQUEST));

        // Assert: onUiUpdateStarting and onUiUpdateCompleted shouldn't be called again.
        assertEquals(1, sideUiContainer.mNumOnUiUpdateStartingReceived);
        assertEquals(1, sideUiContainer.mNumOnUiUpdateCompletedReceived);
    }

    @Test
    public void testUpdateUi_notifiesOnUiUpdateStarting() {
        var sideUiContainer =
                new TestSideUiContainer(
                        mCoordinator, mSideUiContainerView, SideUiId.SIDE_PANEL, AnchorSide.RIGHT);
        mCoordinator.registerSideUiContainer(sideUiContainer);
        mCoordinator.updateUi(
                new UiUpdateRequest(
                        sideUiContainer.getSideUiId(),
                        /* suppressAnimations= */ true,
                        UpdateReason.SIDE_UI_REQUEST));

        assertEquals(1, sideUiContainer.mNumOnUiUpdateStartingReceived);
        assertEquals(Integer.valueOf(0), sideUiContainer.mLastOldReservedWidthOnUpdateStarting);
        assertEquals(
                Integer.valueOf(mSideUiContainerView.getWidth()),
                sideUiContainer.mLastNewReservedWidthOnUpdateStarting);
        assertEquals(HeightType.NOT_APPLICABLE, sideUiContainer.mLastOldHeightTypeOnUpdateStarting);
        assertEquals(
                sideUiContainer.mHeightType, sideUiContainer.mLastNewHeightTypeOnUpdateStarting);
    }

    @Test
    public void testLeftAnchorContainerVisibility() {
        String unexpectedLeft = "Unexpected left container visibility.";
        String unexpectedRight = "Unexpected right container visibility.";
        var sideUiContainer =
                new TestSideUiContainer(
                        mCoordinator, mSideUiContainerView, SideUiId.SIDE_PANEL, AnchorSide.LEFT);
        mCoordinator.registerSideUiContainer(sideUiContainer);
        // Verify starting visibility.
        assertEquals(unexpectedLeft, View.GONE, mLeftAnchorContainer.getVisibility());
        assertEquals(unexpectedRight, View.GONE, mRightAnchorContainer.getVisibility());

        // Start at LEFT.
        var sideUiProperties =
                new UiUpdateRequest(
                        sideUiContainer.getSideUiId(),
                        /* suppressAnimations= */ true,
                        UpdateReason.SIDE_UI_REQUEST);
        mCoordinator.updateUi(sideUiProperties);
        assertEquals(unexpectedLeft, View.VISIBLE, mLeftAnchorContainer.getVisibility());
        assertEquals(unexpectedRight, View.GONE, mRightAnchorContainer.getVisibility());

        // Detach.
        sideUiContainer.mHasContentForTabMap.put(mTab, false);
        mCoordinator.updateUi(sideUiProperties);
        assertEquals(unexpectedLeft, View.GONE, mLeftAnchorContainer.getVisibility());
        assertEquals(unexpectedRight, View.GONE, mRightAnchorContainer.getVisibility());
    }

    @Test
    public void testRightAnchorContainerVisibility() {
        String unexpectedLeft = "Unexpected left container visibility.";
        String unexpectedRight = "Unexpected right container visibility.";
        var sideUiContainer =
                new TestSideUiContainer(
                        mCoordinator, mSideUiContainerView, SideUiId.SIDE_PANEL, AnchorSide.RIGHT);
        mCoordinator.registerSideUiContainer(sideUiContainer);

        // Verify starting visibility.
        assertEquals(unexpectedLeft, View.GONE, mLeftAnchorContainer.getVisibility());
        assertEquals(unexpectedRight, View.GONE, mRightAnchorContainer.getVisibility());

        // Start at RIGHT.
        var sideUiProperties =
                new UiUpdateRequest(
                        sideUiContainer.getSideUiId(),
                        /* suppressAnimations= */ true,
                        UpdateReason.SIDE_UI_REQUEST);
        mCoordinator.updateUi(sideUiProperties);
        assertEquals(unexpectedLeft, View.GONE, mLeftAnchorContainer.getVisibility());
        assertEquals(unexpectedRight, View.VISIBLE, mRightAnchorContainer.getVisibility());

        // Detach.
        sideUiContainer.mHasContentForTabMap.put(mTab, false);
        mCoordinator.updateUi(sideUiProperties);
        assertEquals(unexpectedLeft, View.GONE, mLeftAnchorContainer.getVisibility());
        assertEquals(unexpectedRight, View.GONE, mRightAnchorContainer.getVisibility());
    }

    @Test
    public void testOnTopControlsHeightChanged_updatesToolbarTopMargin() {
        // Set initial params, since these Views aren't actually attached.
        mLeftAnchorContainer.setLayoutParams(new FrameLayout.LayoutParams(0, 0));
        mRightAnchorContainer.setLayoutParams(new FrameLayout.LayoutParams(0, 0));

        var sideUiContainer =
                new TestSideUiContainer(
                        mCoordinator, mSideUiContainerView, SideUiId.SIDE_PANEL, AnchorSide.RIGHT);
        sideUiContainer.mHeightType = HeightType.TOOLBAR;
        mCoordinator.registerSideUiContainer(sideUiContainer);

        // Notify of a top margin change.
        @Px int topMarginPx = 30;
        doReturn(topMarginPx)
                .when(mTopControlsStacker)
                .getHeightFromLayerBottomToTop(TopControlType.TABSTRIP);
        mCoordinator.onTopControlsHeightChanged(topMarginPx, 0);

        // Verify the topMargin is set appropriately.
        MarginLayoutParams leftLayoutParams =
                ((MarginLayoutParams) mLeftAnchorContainer.getLayoutParams());
        assertEquals("Unexpected top margin.", 0, leftLayoutParams.topMargin);

        MarginLayoutParams rightLayoutParams =
                ((MarginLayoutParams) mRightAnchorContainer.getLayoutParams());
        assertEquals("Unexpected top margin.", topMarginPx, rightLayoutParams.topMargin);
    }

    @Test
    public void
            testOnConfigurationChanged_WindowBecomesTooNarrowThenWideEnough_CloseAndReopenSideUi() {
        var sideUiContainer =
                new TestSideUiContainer(
                        mCoordinator, mSideUiContainerView, SideUiId.SIDE_PANEL, AnchorSide.RIGHT);
        mCoordinator.registerSideUiContainer(sideUiContainer);
        sideUiContainer.mMinWidthDp = 200;

        // Open a side UI.
        mCoordinator.updateUi(
                new UiUpdateRequest(
                        sideUiContainer.getSideUiId(),
                        /* suppressAnimations= */ true,
                        UpdateReason.SIDE_UI_REQUEST));

        // Simulate a configuration change that the window becomes too narrow.
        // The new configuration should force TestSideUiContainer#determineShowableWidth() to
        // return 0.
        int minWindowWidthDpForVisibleSideUi =
                MIN_WEB_CONTENTS_WIDTH_DP + sideUiContainer.mMinWidthDp;
        RuntimeEnvironment.setQualifiers(
                "w" + (minWindowWidthDpForVisibleSideUi - 1) + "dp-h1080dp-mdpi");
        mCoordinator.onConfigurationChanged(new Configuration());

        // SideUiContainer should be notified to close itself (detached from its parent).
        assertNull(mSideUiContainerView.getParent());

        // Simulate another configuration change that the window becomes wide enough again.
        // The new configuration should make TestSideUiContainer#determineShowableWidth() return
        // a positive value.
        RuntimeEnvironment.setQualifiers(
                "w" + minWindowWidthDpForVisibleSideUi + "dp-h1080dp-mdpi");
        mCoordinator.onConfigurationChanged(new Configuration());

        // SideUiContainer should be re-opened.
        assertNotEquals(0, mSideUiContainerView.getWidth());
    }

    @Test
    public void testOnConfigurationChanged_SideUiCanStayOpen_SideUiSpecsChanged_ApplyNewSpecs() {
        var sideUiContainer =
                new TestSideUiContainer(
                        mCoordinator, mSideUiContainerView, SideUiId.SIDE_PANEL, AnchorSide.RIGHT);
        sideUiContainer.mMinWidthDp = 200;
        mCoordinator.registerSideUiContainer(sideUiContainer);
        mCoordinator.addObserver(mSideUiObserver);

        // Open a side UI.
        mCoordinator.updateUi(
                new UiUpdateRequest(
                        sideUiContainer.getSideUiId(),
                        /* suppressAnimations= */ true,
                        UpdateReason.SIDE_UI_REQUEST));

        // Simulate a configuration change.
        // The new configuration should force the side UI to have the minimum width, but it can stay
        // open.
        clearInvocations(mSideUiObserver);
        int minWindowWidthDpForVisibleSideUi =
                MIN_WEB_CONTENTS_WIDTH_DP + sideUiContainer.mMinWidthDp;
        RuntimeEnvironment.setQualifiers(
                "w" + minWindowWidthDpForVisibleSideUi + "dp-h1080dp-mdpi");
        mCoordinator.onConfigurationChanged(new Configuration());

        // Verify that observers are notified with the updated specs.
        @Px
        int expectedRightSideUiWidth = ViewUtils.dpToPx(mTestActivity, sideUiContainer.mMinWidthDp);
        SideUiSpecs expectedSideUiSpecs = new SideUiSpecs(0, expectedRightSideUiWidth);
        verify(mSideUiObserver).onSideUiSpecsChangeStarted(eq(expectedSideUiSpecs), any());
        verify(mSideUiObserver).onSideUiSpecsChangeCompleted(eq(expectedSideUiSpecs), any());

        // Verify the container view's width is updated.
        assertEquals(expectedRightSideUiWidth, mSideUiContainerView.getWidth());
    }

    @Test
    public void testOnConfigurationChanged_SideUiCanStayOpen_SideUiSpecsNotChanged_NoOp() {
        var sideUiContainer =
                new TestSideUiContainer(
                        mCoordinator, mSideUiContainerView, SideUiId.SIDE_PANEL, AnchorSide.RIGHT);
        mCoordinator.registerSideUiContainer(sideUiContainer);
        mCoordinator.addObserver(mSideUiObserver);

        // Open a side UI.
        mCoordinator.updateUi(
                new UiUpdateRequest(
                        sideUiContainer.getSideUiId(),
                        /* suppressAnimations= */ true,
                        UpdateReason.SIDE_UI_REQUEST));
        @Px int sideUiWidth = mSideUiContainerView.getWidth();

        // Simulate a configuration change.
        // The new configuration should still have enough width for the initial side UI width.
        clearInvocations(mSideUiObserver);
        int newWindowWidthDp = MIN_WEB_CONTENTS_WIDTH_DP + sideUiContainer.mMaxWidthDp;
        RuntimeEnvironment.setQualifiers("w" + newWindowWidthDp + "dp-h1080dp-mdpi");
        mCoordinator.onConfigurationChanged(new Configuration());

        // Verify that the observer is NOT notified of the showable state or the specs since neither
        // was changed.
        verify(mSideUiObserver, never()).onShowableSideUisUpdated(any());
        verify(mSideUiObserver, never()).onSideUiSpecsChangeStarted(any(), any());
        verify(mSideUiObserver, never()).onSideUiSpecsChangeCompleted(any(), any());

        // Verify the container view's width is unchanged.
        assertEquals(sideUiWidth, mSideUiContainerView.getWidth());
    }

    @Test
    public void testCanShowSideUi() {
        var sideUiContainer =
                new TestSideUiContainer(
                        mCoordinator, mSideUiContainerView, SideUiId.SIDE_PANEL, AnchorSide.RIGHT);
        sideUiContainer.mMinWidthDp = 200;
        mCoordinator.registerSideUiContainer(sideUiContainer);

        // 1. Initially, window is wide (1920dp). Should be able to show SideUi.
        assertTrue(mCoordinator.canShowSideUi(sideUiContainer.getSideUiId()));

        // 2. Shrink window below threshold: minWebContentsWidth (412) + minSidePanelWidth (200) =
        // 612dp.
        int minWindowWidthDpForVisibleSideUi =
                MIN_WEB_CONTENTS_WIDTH_DP + sideUiContainer.mMinWidthDp;
        RuntimeEnvironment.setQualifiers(
                "w" + (minWindowWidthDpForVisibleSideUi - 1) + "dp-h1080dp-mdpi");
        mCoordinator.onConfigurationChanged(new Configuration());

        // Should not be able to show side UI.
        assertFalse(mCoordinator.canShowSideUi(sideUiContainer.getSideUiId()));
    }

    @Test
    public void testOnConfigurationChanged_ShowableContainerIdsChange_NotifyObservers() {
        var sideUiContainer =
                new TestSideUiContainer(
                        mCoordinator, mSideUiContainerView, SideUiId.SIDE_PANEL, AnchorSide.RIGHT);
        sideUiContainer.mMinWidthDp = 200;
        mCoordinator.registerSideUiContainer(sideUiContainer);
        mCoordinator.addObserver(mSideUiObserver);
        clearInvocations(mSideUiObserver);

        // 1. Shrink window so side UI cannot be shown.
        int minWindowWidthDpForVisibleSideUi =
                MIN_WEB_CONTENTS_WIDTH_DP + sideUiContainer.mMinWidthDp;
        RuntimeEnvironment.setQualifiers(
                "w" + (minWindowWidthDpForVisibleSideUi - 1) + "dp-h1080dp-mdpi");
        mCoordinator.onConfigurationChanged(new Configuration());

        // Verify the observer is notified that the container can no longer be shown.
        ArgumentCaptor<SideUiShowability> showabilityCaptor =
                ArgumentCaptor.forClass(SideUiShowability.class);
        verify(mSideUiObserver).onShowableSideUisUpdated(showabilityCaptor.capture());
        assertTrue(showabilityCaptor.getValue().mShowableSideUiIds.isEmpty());
        assertEquals(
                Set.of(SideUiId.SIDE_PANEL), showabilityCaptor.getValue().mUnshowableSideUiIds);

        clearInvocations(mSideUiObserver);

        // 2. Grow window back to wide.
        RuntimeEnvironment.setQualifiers(
                "w" + minWindowWidthDpForVisibleSideUi + "dp-h1080dp-mdpi");
        mCoordinator.onConfigurationChanged(new Configuration());

        // Verify the observer is notified that the container can be shown again.
        verify(mSideUiObserver).onShowableSideUisUpdated(showabilityCaptor.capture());
        assertEquals(Set.of(SideUiId.SIDE_PANEL), showabilityCaptor.getValue().mShowableSideUiIds);
        assertTrue(showabilityCaptor.getValue().mUnshowableSideUiIds.isEmpty());
    }

    @Test
    public void testEndAnimations_BeforeTransitionStarts_EndTransitionAndNotifyObservers() {
        // Arrange:
        var sideUiContainer =
                new TestSideUiContainer(
                        mCoordinator, mSideUiContainerView, SideUiId.SIDE_PANEL, AnchorSide.RIGHT);
        mCoordinator.registerSideUiContainer(sideUiContainer);

        mCoordinator.addObserver(mSideUiObserver);
        clearInvocations(mSideUiObserver);

        mCoordinator.updateUi(
                new UiUpdateRequest(
                        sideUiContainer.getSideUiId(),
                        /* suppressAnimations= */ false,
                        UpdateReason.SIDE_UI_REQUEST));
        assertEquals(1, sideUiContainer.mNumOnLayoutConstraintsUpdatedCalls);

        // Act: Immediately call endAnimations() after updateUi().
        // The transition hasn't started at this point.
        mCoordinator.endAnimations();

        // Assert: SideUiContainer has the correct width and received onUiUpdateCompleted().
        @Px int expectedWidth = ViewUtils.dpToPx(mTestActivity, sideUiContainer.mMaxWidthDp);
        assertEquals(expectedWidth, mSideUiContainerView.getWidth());
        assertEquals(1, sideUiContainer.mNumOnLayoutConstraintsUpdatedCalls);
        assertEquals(1, sideUiContainer.mNumOnUiUpdateCompletedReceived);
        assertEquals(Integer.valueOf(0), sideUiContainer.mLastOldReservedWidthOnUpdateCompleted);
        assertEquals(
                Integer.valueOf(expectedWidth),
                sideUiContainer.mLastNewReservedWidthOnUpdateCompleted);

        // Assert: SideUiObserver received onSideUiSpecsChangeStarted() and
        // onSideUiSpecsChangeCompleted().
        SideUiSpecs expectedSideUiSpecs = new SideUiSpecs(0, expectedWidth);
        verify(mSideUiObserver).onSideUiSpecsChangeStarted(eq(expectedSideUiSpecs), any());
        verify(mSideUiObserver).onSideUiSpecsChangeCompleted(eq(expectedSideUiSpecs), any());
    }

    @Test
    public void testGetCurrentSideUiSpecs_CommittedOnlyWhenTheTransitionEnds() {
        var sideUiContainer =
                new TestSideUiContainer(
                        mCoordinator, mSideUiContainerView, SideUiId.SIDE_PANEL, AnchorSide.RIGHT);
        mCoordinator.registerSideUiContainer(sideUiContainer);

        mCoordinator.updateUi(
                new UiUpdateRequest(
                        sideUiContainer.getSideUiId(),
                        /* suppressAnimations= */ false,
                        UpdateReason.SIDE_UI_REQUEST));

        // The new specs are not current yet: anything queried during the transition, e.g. a
        // freshly created NewTabPage, must inset itself by the width that is still in effect.
        assertEquals(0, mCoordinator.getCurrentSideUiSpecs().getReservedWidth(AnchorSide.RIGHT));
        assertEquals(0, mCoordinator.getCurrentSideUiSpecs().getRenderedWidth(AnchorSide.RIGHT));

        mCoordinator.endAnimations();

        @Px int expectedWidth = ViewUtils.dpToPx(mTestActivity, sideUiContainer.mMaxWidthDp);
        SideUiSpecs currentSpecs = mCoordinator.getCurrentSideUiSpecs();
        assertEquals(expectedWidth, currentSpecs.getReservedWidth(AnchorSide.RIGHT));
        assertEquals(expectedWidth, currentSpecs.getRenderedWidth(AnchorSide.RIGHT));
    }

    @Test
    public void testDestroy_ClearsCurrentState() {
        var sideUiContainer =
                new TestSideUiContainer(
                        mCoordinator, mSideUiContainerView, SideUiId.SIDE_PANEL, AnchorSide.RIGHT);
        sideUiContainer.mSupportsManualResize = true;
        mCoordinator.registerSideUiContainer(sideUiContainer);
        mCoordinator.updateUi(
                new UiUpdateRequest(
                        sideUiContainer.getSideUiId(),
                        /* suppressAnimations= */ true,
                        UpdateReason.SIDE_UI_REQUEST));
        View resizeHandleView = mCoordinator.getResizeHandleViewForTesting(AnchorSide.RIGHT);
        assertNotNull(resizeHandleView);
        assertNotEquals(0, mCoordinator.getCurrentSideUiSpecs().getReservedWidth(AnchorSide.RIGHT));

        mCoordinator.destroy();

        assertEquals(0, mCoordinator.getCurrentSideUiSpecs().getReservedWidth(AnchorSide.RIGHT));
        assertEquals(0, mCoordinator.getCurrentSideUiSpecs().getRenderedWidth(AnchorSide.RIGHT));
        assertNull(resizeHandleView.getParent());
    }

    @Test
    public void testUpdateUi_ResizeLive_NotAnimatedAndReportedAsLive() {
        var sideUiContainer =
                new TestSideUiContainer(
                        mCoordinator, mSideUiContainerView, SideUiId.SIDE_PANEL, AnchorSide.RIGHT);
        mCoordinator.registerSideUiContainer(sideUiContainer);
        mCoordinator.addObserver(mSideUiObserver);

        // Open the side UI, then simulate one frame of a manual resize.
        mCoordinator.updateUi(
                new UiUpdateRequest(sideUiContainer.getSideUiId(), /* suppressAnimations= */ true));
        clearInvocations(mSideUiObserver);
        sideUiContainer.mMaxWidthDp -= 50;

        UiUpdateRequest liveRequest =
                new UiUpdateRequest(
                        sideUiContainer.getSideUiId(),
                        /* suppressAnimations= */ true,
                        UpdateReason.RESIZE_LIVE);
        mCoordinator.updateUi(liveRequest);

        // Assert: the new width is applied without an animation, and observers receive the live
        // request.
        @Px int expectedWidth = ViewUtils.dpToPx(mTestActivity, sideUiContainer.mMaxWidthDp);
        assertEquals(expectedWidth, mSideUiContainerView.getWidth());
        verify(mSideUiObserver)
                .onSideUiSpecsChangeStarted(eq(new SideUiSpecs(0, expectedWidth)), eq(liveRequest));
        verify(mSideUiObserver)
                .onSideUiSpecsChangeCompleted(
                        eq(new SideUiSpecs(0, expectedWidth)), eq(liveRequest));
    }

    @Test
    public void testUpdateUi_ResizeCommitted_NotifiesObserversWithoutSpecsDiff() {
        var sideUiContainer =
                new TestSideUiContainer(
                        mCoordinator, mSideUiContainerView, SideUiId.SIDE_PANEL, AnchorSide.RIGHT);
        mCoordinator.registerSideUiContainer(sideUiContainer);
        mCoordinator.addObserver(mSideUiObserver);

        // Open the side UI, then commit a resize at the width already applied.
        mCoordinator.updateUi(
                new UiUpdateRequest(sideUiContainer.getSideUiId(), /* suppressAnimations= */ true));
        clearInvocations(mSideUiObserver);

        UiUpdateRequest committedRequest =
                new UiUpdateRequest(
                        sideUiContainer.getSideUiId(),
                        /* suppressAnimations= */ true,
                        UpdateReason.RESIZE_COMMITTED);
        mCoordinator.updateUi(committedRequest);

        // Assert: observers are notified even though the specs did not change.
        @Px int expectedWidth = ViewUtils.dpToPx(mTestActivity, sideUiContainer.mMaxWidthDp);
        verify(mSideUiObserver)
                .onSideUiSpecsChangeStarted(
                        eq(new SideUiSpecs(0, expectedWidth)), eq(committedRequest));
        verify(mSideUiObserver)
                .onSideUiSpecsChangeCompleted(
                        eq(new SideUiSpecs(0, expectedWidth)), eq(committedRequest));
    }

    @Test
    public void testLayoutStateObserver_HubLayout_HidesAndShowsView() {
        mLeftAnchorContainer.setVisibility(View.VISIBLE);
        mRightAnchorContainer.setVisibility(View.GONE);

        mLayoutStateProviderSupplier.set(mLayoutStateProvider);
        RobolectricUtil.runAllBackgroundAndUi();
        verify(mLayoutStateProvider).addObserver(mLayoutStateObserverCaptor.capture());
        LayoutStateObserver observer = mLayoutStateObserverCaptor.getValue();

        observer.onFinishedShowing(LayoutType.HUB);
        assertEquals(View.INVISIBLE, mLeftAnchorContainer.getVisibility());
        assertEquals(View.GONE, mRightAnchorContainer.getVisibility());

        observer.onStartedHiding(LayoutType.HUB);
        assertEquals(View.VISIBLE, mLeftAnchorContainer.getVisibility());
        assertEquals(View.GONE, mRightAnchorContainer.getVisibility());
    }

    @Test
    public void testLayoutStateObserver_HubLayoutAlreadyVisible() {
        mLeftAnchorContainer.setVisibility(View.VISIBLE);
        doReturn(true).when(mLayoutStateProvider).isLayoutVisible(LayoutType.HUB);

        mLayoutStateProviderSupplier.set(mLayoutStateProvider);
        RobolectricUtil.runAllBackgroundAndUi();
        assertEquals(View.INVISIBLE, mLeftAnchorContainer.getVisibility());
    }

    @Test
    public void testLayoutStateObserver_OtherLayoutsIgnored() {
        mLeftAnchorContainer.setVisibility(View.VISIBLE);

        mLayoutStateProviderSupplier.set(mLayoutStateProvider);
        RobolectricUtil.runAllBackgroundAndUi();
        verify(mLayoutStateProvider).addObserver(mLayoutStateObserverCaptor.capture());
        LayoutStateObserver observer = mLayoutStateObserverCaptor.getValue();

        observer.onFinishedShowing(LayoutType.BROWSING);
        assertEquals(View.VISIBLE, mLeftAnchorContainer.getVisibility());

        observer.onStartedHiding(LayoutType.BROWSING);
        assertEquals(View.VISIBLE, mLeftAnchorContainer.getVisibility());
    }

    @Test
    public void testUpdateUi_InitialHeightTypeWebContents_UsesTopControlsStackerHeight() {
        int topControlsTotalHeight = 56;
        doReturn(topControlsTotalHeight)
                .when(mTopControlsStacker)
                .getVisibleTopControlsTotalHeight();

        var sideUiContainer =
                new TestSideUiContainer(
                        mCoordinator, mSideUiContainerView, SideUiId.SIDE_PANEL, AnchorSide.RIGHT);
        sideUiContainer.mHeightType = HeightType.WEB_CONTENTS;
        mCoordinator.registerSideUiContainer(sideUiContainer);

        mCoordinator.updateUi(
                new UiUpdateRequest(
                        sideUiContainer.getSideUiId(),
                        /* suppressAnimations= */ true,
                        UpdateReason.SIDE_UI_REQUEST));

        MarginLayoutParams rightLayoutParams =
                (MarginLayoutParams) mRightAnchorContainer.getLayoutParams();
        assertEquals(topControlsTotalHeight, rightLayoutParams.topMargin);
    }

    @Test
    public void testUpdateUi_HeightTypeWebContents_whenBookmarkBarIsShowing() {
        int topControlsTotalHeight = 56;
        int hairlineHeight = 1;
        doReturn(topControlsTotalHeight)
                .when(mTopControlsStacker)
                .getVisibleTopControlsTotalHeight();
        doReturn(true).when(mTopControlsStacker).isLayerAtBottom(TopControlType.BOOKMARK_BAR);
        doReturn(hairlineHeight)
                .when(mBrowserControlsVisibilityManager)
                .getTopControlsHairlineHeight();

        var sideUiContainer =
                new TestSideUiContainer(
                        mCoordinator, mSideUiContainerView, SideUiId.SIDE_PANEL, AnchorSide.RIGHT);
        sideUiContainer.mHeightType = HeightType.WEB_CONTENTS;
        mCoordinator.registerSideUiContainer(sideUiContainer);

        mCoordinator.updateUi(
                new UiUpdateRequest(
                        sideUiContainer.getSideUiId(),
                        /* suppressAnimations= */ true,
                        UpdateReason.SIDE_UI_REQUEST));

        MarginLayoutParams rightLayoutParams =
                (MarginLayoutParams) mRightAnchorContainer.getLayoutParams();
        assertEquals(topControlsTotalHeight - hairlineHeight, rightLayoutParams.topMargin);
    }

    @Test
    public void testUpdateUi_HeightTypeChanges_UpdatesTopMargin() {
        mRightAnchorContainer.setLayoutParams(
                new FrameLayout.LayoutParams(
                        ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.MATCH_PARENT));

        int topControlsTotalHeight = 56;
        doReturn(topControlsTotalHeight)
                .when(mTopControlsStacker)
                .getVisibleTopControlsTotalHeight();

        var sideUiContainer =
                new TestSideUiContainer(
                        mCoordinator, mSideUiContainerView, SideUiId.SIDE_PANEL, AnchorSide.RIGHT);
        sideUiContainer.mHeightType = HeightType.TOOLBAR;
        mCoordinator.registerSideUiContainer(sideUiContainer);

        mCoordinator.updateUi(
                new UiUpdateRequest(
                        sideUiContainer.getSideUiId(),
                        /* suppressAnimations= */ true,
                        UpdateReason.SIDE_UI_REQUEST));

        MarginLayoutParams rightLayoutParams =
                (MarginLayoutParams) mRightAnchorContainer.getLayoutParams();
        assertEquals(HEIGHT_TO_TABSTRIP_BOTTOM, rightLayoutParams.topMargin);

        sideUiContainer.mHeightType = HeightType.WEB_CONTENTS;
        mCoordinator.updateUi(
                new UiUpdateRequest(
                        sideUiContainer.getSideUiId(),
                        /* suppressAnimations= */ true,
                        UpdateReason.SIDE_UI_REQUEST));

        // Verifies the top margin reflects the change in HeightType.
        rightLayoutParams = (MarginLayoutParams) mRightAnchorContainer.getLayoutParams();
        assertEquals(topControlsTotalHeight, rightLayoutParams.topMargin);
    }

    @Test
    public void
            testUpdateUi_HeightTypeChanges_TopControlsStackerChangedBeforeUpdateUi_NotifiesContainer() {
        mRightAnchorContainer.setLayoutParams(
                new FrameLayout.LayoutParams(
                        ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.MATCH_PARENT));

        int topControlsTotalHeight = 56;
        doReturn(topControlsTotalHeight)
                .when(mTopControlsStacker)
                .getVisibleTopControlsTotalHeight();

        var sideUiContainer =
                new TestSideUiContainer(
                        mCoordinator, mSideUiContainerView, SideUiId.SIDE_PANEL, AnchorSide.RIGHT);
        sideUiContainer.mHeightType = HeightType.TOOLBAR;
        mCoordinator.registerSideUiContainer(sideUiContainer);

        mCoordinator.updateUi(
                new UiUpdateRequest(
                        sideUiContainer.getSideUiId(),
                        /* suppressAnimations= */ true,
                        UpdateReason.SIDE_UI_REQUEST));

        assertEquals(
                HeightType.TOOLBAR,
                mCoordinator.getCurrentSideUiSpecs().getHeightType(AnchorSide.RIGHT));
        assertEquals(
                HeightType.NOT_APPLICABLE, sideUiContainer.mLastOldHeightTypeOnUpdateCompleted);
        assertEquals(HeightType.TOOLBAR, sideUiContainer.mLastNewHeightTypeOnUpdateCompleted);
        assertEquals(1, sideUiContainer.mNumOnUiUpdateCompletedReceived);

        // Simulate TopControlsStacker changing heights before updateUi is called (e.g., when
        // switching from horizontal tabs to vertical tabs, tab strip layer height becomes 0).
        lenient()
                .doReturn(0)
                .when(mTopControlsStacker)
                .getHeightFromLayerBottomToTop(TopControlType.TABSTRIP);

        sideUiContainer.mHeightType = HeightType.WEB_CONTENTS;
        mCoordinator.updateUi(
                new UiUpdateRequest(
                        sideUiContainer.getSideUiId(),
                        /* suppressAnimations= */ true,
                        UpdateReason.SIDE_UI_REQUEST));

        assertEquals(
                HeightType.WEB_CONTENTS,
                mCoordinator.getCurrentSideUiSpecs().getHeightType(AnchorSide.RIGHT));
        assertEquals(HeightType.TOOLBAR, sideUiContainer.mLastOldHeightTypeOnUpdateCompleted);
        assertEquals(HeightType.WEB_CONTENTS, sideUiContainer.mLastNewHeightTypeOnUpdateCompleted);
        assertEquals(2, sideUiContainer.mNumOnUiUpdateCompletedReceived);
    }

    @Test
    public void testUpdateUi_BothHeightAndWidthChange_NoAnimation() {
        mRightAnchorContainer.setLayoutParams(
                new FrameLayout.LayoutParams(
                        ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.MATCH_PARENT));

        int topControlsTotalHeight = 56;
        doReturn(topControlsTotalHeight)
                .when(mTopControlsStacker)
                .getVisibleTopControlsTotalHeight();

        doReturn(50)
                .when(mTopControlsStacker)
                .getHeightFromLayerBottomToTop(TopControlType.TABSTRIP);

        var sideUiContainer =
                new TestSideUiContainer(
                        mCoordinator, mSideUiContainerView, SideUiId.SIDE_PANEL, AnchorSide.RIGHT);
        sideUiContainer.mMinWidthDp = 300;
        sideUiContainer.mMaxWidthDp = 300;
        sideUiContainer.mHeightType = HeightType.TOOLBAR;
        mCoordinator.registerSideUiContainer(sideUiContainer);

        mCoordinator.addObserver(mSideUiObserver);

        mCoordinator.updateUi(
                new UiUpdateRequest(
                        sideUiContainer.getSideUiId(),
                        /* suppressAnimations= */ false,
                        UpdateReason.SIDE_UI_REQUEST));

        verify(mSideUiObserver).onSideUiSpecsChangeStarted(any(), any());

        mCoordinator.endAnimations();
        RobolectricUtil.runAllBackgroundAndUi();
        clearInvocations(mSideUiObserver);

        sideUiContainer.mMinWidthDp = 400;
        sideUiContainer.mMaxWidthDp = 400;
        sideUiContainer.mHeightType = HeightType.WEB_CONTENTS;
        doReturn(100).when(mTopControlsStacker).getVisibleTopControlsTotalHeight();
        mCoordinator.updateUi(
                new UiUpdateRequest(
                        sideUiContainer.getSideUiId(),
                        /* suppressAnimations= */ false,
                        UpdateReason.SIDE_UI_REQUEST));

        // Verifies changes in both width/height suppressed animation.
        verify(mSideUiObserver).onSideUiSpecsChangeStarted(any(), any());
        verify(mSideUiObserver).onSideUiSpecsChangeCompleted(any(), any());
    }

    @Test
    public void testFullscreenEvents_TriggerUiUpdate() {
        var sideUiContainer =
                new TestSideUiContainer(
                        mCoordinator, mSideUiContainerView, SideUiId.SIDE_PANEL, AnchorSide.RIGHT);
        mCoordinator.registerSideUiContainer(sideUiContainer);
        mCoordinator.updateUi(
                new UiUpdateRequest(
                        sideUiContainer.getSideUiId(),
                        /* suppressAnimations= */ true,
                        UpdateReason.SIDE_UI_REQUEST));

        // When entering fullscreen, getPersistentFullscreenMode returns true.
        doReturn(true).when(mFullscreenManager).getPersistentFullscreenMode();
        mCoordinator.onEnterFullscreen(/* tab= */ null, /* options= */ null);

        // Container determineMinWidth and determineShowableSize received isFullscreen = true.
        assertTrue(sideUiContainer.mLastDetermineMinWidthIsFullscreen);
        assertTrue(sideUiContainer.mLastIsFullscreen);

        // When exiting fullscreen, getPersistentFullscreenMode returns false.
        doReturn(false).when(mFullscreenManager).getPersistentFullscreenMode();
        mCoordinator.onExitFullscreen(/* tab= */ null);

        assertFalse(sideUiContainer.mLastDetermineMinWidthIsFullscreen);
        assertFalse(sideUiContainer.mLastIsFullscreen);
    }

    @Test
    public void testUpdateUi_FullscreenMode_GivesMarginForTopControlsZero() {
        int topControlsTotalHeight = 56;
        doReturn(topControlsTotalHeight)
                .when(mTopControlsStacker)
                .getVisibleTopControlsTotalHeight();

        var sideUiContainer =
                new TestSideUiContainer(
                        mCoordinator, mSideUiContainerView, SideUiId.SIDE_PANEL, AnchorSide.RIGHT);
        sideUiContainer.mHeightType = HeightType.WEB_CONTENTS;
        mCoordinator.registerSideUiContainer(sideUiContainer);

        doReturn(true).when(mFullscreenManager).getPersistentFullscreenMode();
        mCoordinator.updateUi(
                new UiUpdateRequest(
                        sideUiContainer.getSideUiId(),
                        /* suppressAnimations= */ true,
                        UpdateReason.SIDE_UI_REQUEST));

        MarginLayoutParams rightLayoutParams =
                (MarginLayoutParams) mRightAnchorContainer.getLayoutParams();
        assertEquals(0, rightLayoutParams.topMargin);
    }

    @Test
    public void testBrowserControlsVisibility_whenSideUiShownAndHidden() {
        var sideUiContainer =
                new TestSideUiContainer(
                        mCoordinator, mSideUiContainerView, SideUiId.SIDE_PANEL, AnchorSide.RIGHT);
        mCoordinator.registerSideUiContainer(sideUiContainer);

        // Opening side UI should lock browser controls to SHOWN.
        mCoordinator.updateUi(
                new UiUpdateRequest(
                        sideUiContainer.getSideUiId(),
                        /* suppressAnimations= */ true,
                        UpdateReason.SIDE_UI_REQUEST));
        assertEquals(1, mBrowserControlsVisibilityDelegate.mShowCount);
        assertEquals(BrowserControlsState.SHOWN, (int) mBrowserControlsVisibilityDelegate.get());

        // Closing side UI should release the persistent showing token.
        sideUiContainer.mHasContentForTabMap.put(mTab, false);
        mCoordinator.updateUi(
                new UiUpdateRequest(
                        sideUiContainer.getSideUiId(),
                        /* suppressAnimations= */ true,
                        UpdateReason.SIDE_UI_REQUEST));
        assertEquals(1, mBrowserControlsVisibilityDelegate.mReleaseCount);
        assertEquals(BrowserControlsState.BOTH, (int) mBrowserControlsVisibilityDelegate.get());
    }

    @Test
    public void testBrowserControlsVisibility_multipleContainers() {
        var leftContainer =
                new TestSideUiContainer(
                        mCoordinator,
                        mSideUiContainerView,
                        SideUiId.VERTICAL_TABS,
                        AnchorSide.LEFT);
        View rightView = new View(mTestActivity);
        var rightContainer =
                new TestSideUiContainer(
                        mCoordinator, rightView, SideUiId.SIDE_PANEL, AnchorSide.RIGHT);

        mCoordinator.registerSideUiContainer(leftContainer);
        mCoordinator.registerSideUiContainer(rightContainer);

        // Showing left container acquires token.
        mCoordinator.updateUi(
                new UiUpdateRequest(
                        leftContainer.getSideUiId(),
                        /* suppressAnimations= */ true,
                        UpdateReason.SIDE_UI_REQUEST));
        assertEquals(1, mBrowserControlsVisibilityDelegate.mShowCount);
        assertEquals(0, mBrowserControlsVisibilityDelegate.mReleaseCount);
        assertEquals(BrowserControlsState.SHOWN, (int) mBrowserControlsVisibilityDelegate.get());

        // Showing right container as well should not acquire another token.
        mCoordinator.updateUi(
                new UiUpdateRequest(
                        rightContainer.getSideUiId(),
                        /* suppressAnimations= */ true,
                        UpdateReason.SIDE_UI_REQUEST));
        assertEquals(1, mBrowserControlsVisibilityDelegate.mShowCount);
        assertEquals(0, mBrowserControlsVisibilityDelegate.mReleaseCount);

        // Hiding left container while right container is still showing should not release the
        // token.
        leftContainer.mHasContentForTabMap.put(mTab, false);
        mCoordinator.updateUi(
                new UiUpdateRequest(
                        leftContainer.getSideUiId(),
                        /* suppressAnimations= */ true,
                        UpdateReason.SIDE_UI_REQUEST));
        assertEquals(0, mBrowserControlsVisibilityDelegate.mReleaseCount);
        assertEquals(BrowserControlsState.SHOWN, (int) mBrowserControlsVisibilityDelegate.get());

        // Hiding right container (all containers hidden) should release the token.
        rightContainer.mHasContentForTabMap.put(mTab, false);
        mCoordinator.updateUi(
                new UiUpdateRequest(
                        rightContainer.getSideUiId(),
                        /* suppressAnimations= */ true,
                        UpdateReason.SIDE_UI_REQUEST));
        assertEquals(1, mBrowserControlsVisibilityDelegate.mReleaseCount);
        assertEquals(BrowserControlsState.BOTH, (int) mBrowserControlsVisibilityDelegate.get());
    }

    @Test
    public void testBrowserControlsVisibility_destroyReleasesToken() {
        var sideUiContainer =
                new TestSideUiContainer(
                        mCoordinator, mSideUiContainerView, SideUiId.SIDE_PANEL, AnchorSide.RIGHT);
        mCoordinator.registerSideUiContainer(sideUiContainer);

        mCoordinator.updateUi(
                new UiUpdateRequest(
                        sideUiContainer.getSideUiId(),
                        /* suppressAnimations= */ true,
                        UpdateReason.SIDE_UI_REQUEST));
        assertEquals(1, mBrowserControlsVisibilityDelegate.mShowCount);
        assertEquals(BrowserControlsState.SHOWN, (int) mBrowserControlsVisibilityDelegate.get());

        mCoordinator.destroy();
        assertEquals(1, mBrowserControlsVisibilityDelegate.mReleaseCount);
        assertEquals(BrowserControlsState.BOTH, (int) mBrowserControlsVisibilityDelegate.get());
    }

    @Test
    public void testBrowserControlsVisibility_destroyWithoutBeingVisible() {
        mCoordinator.destroy();
        assertEquals(0, mBrowserControlsVisibilityDelegate.mReleaseCount);
    }

    @Test
    public void testBrowserControlsVisibility_whenShouldLockTopControlsIsFalse() {
        var sideUiContainer =
                new TestSideUiContainer(
                        mCoordinator, mSideUiContainerView, SideUiId.SIDE_PANEL, AnchorSide.RIGHT);
        sideUiContainer.mShouldLockTopControls = false;
        mCoordinator.registerSideUiContainer(sideUiContainer);

        // Opening side UI when shouldLockTopControls is false should not acquire token.
        mCoordinator.updateUi(
                new UiUpdateRequest(
                        sideUiContainer.getSideUiId(),
                        /* suppressAnimations= */ true,
                        UpdateReason.SIDE_UI_REQUEST));
        assertEquals(0, mBrowserControlsVisibilityDelegate.mShowCount);
        assertEquals(0, mBrowserControlsVisibilityDelegate.mReleaseCount);
        assertEquals(BrowserControlsState.BOTH, (int) mBrowserControlsVisibilityDelegate.get());
    }

    @Test
    public void testGetExpectedSideUiSpecsForTab() {
        Tab tabWithSideUi = mock(Tab.class);
        Tab tabWithoutSideUi = mock(Tab.class);

        var sideUiContainer =
                new TestSideUiContainer(
                        mCoordinator, mSideUiContainerView, SideUiId.SIDE_PANEL, AnchorSide.RIGHT);
        sideUiContainer.mMaxWidthDp = 300;
        sideUiContainer.mHeightType = HeightType.TOOLBAR;
        sideUiContainer.mHasContentForTabMap.put(tabWithSideUi, true);
        sideUiContainer.mHasContentForTabMap.put(tabWithoutSideUi, false);

        mCoordinator.registerSideUiContainer(sideUiContainer);

        // For tabWithSideUi, side panel has content to show -> expected width is 300px (at mdpi).
        SideUiSpecs specsForTabWithSideUi =
                mCoordinator.getExpectedSideUiSpecsForTab(tabWithSideUi);
        assertEquals(300, specsForTabWithSideUi.getReservedWidth(AnchorSide.RIGHT));
        assertEquals(HeightType.TOOLBAR, specsForTabWithSideUi.getHeightType(AnchorSide.RIGHT));

        // For tabWithoutSideUi, side panel has no content to show -> expected width is 0.
        SideUiSpecs specsForTabWithoutSideUi =
                mCoordinator.getExpectedSideUiSpecsForTab(tabWithoutSideUi);
        assertEquals(0, specsForTabWithoutSideUi.getReservedWidth(AnchorSide.RIGHT));
        assertEquals(
                HeightType.NOT_APPLICABLE,
                specsForTabWithoutSideUi.getHeightType(AnchorSide.RIGHT));
        assertEquals(0, sideUiContainer.mNumOnLayoutConstraintsUpdatedCalls);
    }

    @Test
    public void testResizeHandle_FollowsContainerLifecycle() {
        var sideUiContainer =
                new TestSideUiContainer(
                        mCoordinator, mSideUiContainerView, SideUiId.SIDE_PANEL, AnchorSide.RIGHT);
        sideUiContainer.mSupportsManualResize = true;
        mCoordinator.registerSideUiContainer(sideUiContainer);
        assertNull(mCoordinator.getResizeHandleViewForTesting(AnchorSide.RIGHT));

        UiUpdateRequest uiUpdateRequest =
                new UiUpdateRequest(
                        sideUiContainer.getSideUiId(),
                        /* suppressAnimations= */ true,
                        UpdateReason.SIDE_UI_REQUEST);
        mCoordinator.updateUi(uiUpdateRequest);
        SideUiResizeHandleView resizeHandleView =
                (SideUiResizeHandleView)
                        mCoordinator.getResizeHandleViewForTesting(AnchorSide.RIGHT);
        assertNotNull(resizeHandleView);
        View stripView = resizeHandleView.getStripViewForTesting();
        assertEquals(View.VISIBLE, resizeHandleView.getVisibility());
        assertEquals(mResizeHandleContainer, resizeHandleView.getParent());
        assertEquals(
                WINDOW_SIZE_PX.getWidth()
                        - mCoordinator.getCurrentSideUiSpecs().getRenderedWidth(AnchorSide.RIGHT),
                Math.round(resizeHandleView.getX() + stripView.getX()));
        assertEquals(
                ((MarginLayoutParams) mRightAnchorContainer.getLayoutParams()).topMargin,
                resizeHandleView.getTop());
        assertEquals(WINDOW_SIZE_PX.getHeight(), resizeHandleView.getBottom());

        // An animated resize moves the handle to the anchor container's new inner edge.
        sideUiContainer.mMaxWidthDp += 100;
        requestUiUpdate(sideUiContainer, /* suppressAnimations= */ false);
        mCoordinator.endAnimations();
        RobolectricUtil.runAllBackgroundAndUi();
        assertEquals(
                WINDOW_SIZE_PX.getWidth()
                        - mCoordinator.getCurrentSideUiSpecs().getRenderedWidth(AnchorSide.RIGHT),
                Math.round(resizeHandleView.getX() + stripView.getX()));

        // A container that stops being resizable hides the handle, but keeps it laid out.
        sideUiContainer.mSupportsManualResize = false;
        mCoordinator.updateUi(uiUpdateRequest);
        assertEquals(View.INVISIBLE, resizeHandleView.getVisibility());

        // Animated close slides the handle out while visible, then hides it without removing it.
        sideUiContainer.mSupportsManualResize = true;
        mCoordinator.updateUi(uiUpdateRequest);
        sideUiContainer.mHasContentForTabMap.put(mTab, false);
        requestUiUpdate(sideUiContainer, /* suppressAnimations= */ false);
        assertEquals(View.VISIBLE, resizeHandleView.getVisibility());
        assertEquals(
                mRightAnchorContainer.getTranslationX(),
                resizeHandleView.getTranslationX(),
                /* delta= */ 0f);
        mCoordinator.endAnimations();
        assertEquals(
                resizeHandleView, mCoordinator.getResizeHandleViewForTesting(AnchorSide.RIGHT));
        assertEquals(View.INVISIBLE, resizeHandleView.getVisibility());

        // Unregistering the container removes the handle.
        mCoordinator.unregisterSideUiContainer(sideUiContainer);
        assertNull(mCoordinator.getResizeHandleViewForTesting(AnchorSide.RIGHT));
        assertNull(resizeHandleView.getParent());
    }

    @Test
    public void testResizeHandle_NotCreatedForNonResizableContainer() {
        var sideUiContainer =
                new TestSideUiContainer(
                        mCoordinator, mSideUiContainerView, SideUiId.SIDE_PANEL, AnchorSide.RIGHT);
        mCoordinator.registerSideUiContainer(sideUiContainer);

        mCoordinator.updateUi(
                new UiUpdateRequest(
                        sideUiContainer.getSideUiId(),
                        /* suppressAnimations= */ true,
                        UpdateReason.SIDE_UI_REQUEST));

        assertNull(mCoordinator.getResizeHandleViewForTesting(AnchorSide.RIGHT));
    }

    @Test
    public void testPauseSideUiUpdates_WindowTooNarrow_KeepsPausedSizeUntilResumed() {
        // Arrange: Show a container and pause its UI updates.
        var sideUiContainer =
                new TestSideUiContainer(
                        mCoordinator,
                        mSideUiContainerView,
                        SideUiId.VERTICAL_TABS,
                        AnchorSide.LEFT);
        sideUiContainer.mMinWidthDp = 200;
        mCoordinator.registerSideUiContainer(sideUiContainer);
        requestUiUpdate(sideUiContainer, /* suppressAnimations= */ true);
        @Px int pausedWidth = ViewUtils.dpToPx(mTestActivity, sideUiContainer.mMaxWidthDp);
        assertEquals(pausedWidth, mSideUiContainerView.getWidth());

        mCoordinator.pauseSideUiUpdates(SideUiId.VERTICAL_TABS);
        assertTrue(mCoordinator.areSideUiUpdatesPaused(SideUiId.VERTICAL_TABS));

        mCoordinator.addObserver(mSideUiObserver);
        clearInvocations(mSideUiObserver);
        int numUpdatesStarting = sideUiContainer.mNumOnUiUpdateStartingReceived;
        int numUpdatesCompleted = sideUiContainer.mNumOnUiUpdateCompletedReceived;

        // Act: Make the window too narrow for the container.
        setWindowWidthDp(MIN_WEB_CONTENTS_WIDTH_DP + sideUiContainer.mMinWidthDp - 1);

        // Assert: The container keeps reserving its paused width.
        verify(mSideUiObserver, never()).onSideUiSpecsChangeStarted(any(), any());
        verify(mSideUiObserver, never()).onSideUiSpecsChangeCompleted(any(), any());
        assertEquals(
                pausedWidth,
                mCoordinator.getCurrentSideUiSpecs().getReservedWidth(AnchorSide.LEFT));
        assertTrue(mCoordinator.isSideUiShowing(SideUiId.VERTICAL_TABS));
        assertTrue(mCoordinator.canShowSideUi(SideUiId.VERTICAL_TABS));

        // Assert: The container's View keeps its paused size, and the container isn't notified.
        assertEquals(mLeftAnchorContainer, mSideUiContainerView.getParent());
        assertEquals(View.VISIBLE, mLeftAnchorContainer.getVisibility());
        assertEquals(pausedWidth, mSideUiContainerView.getWidth());
        assertEquals(0, sideUiContainer.mNumOnWillAutoCloseReceived);
        assertEquals(numUpdatesStarting, sideUiContainer.mNumOnUiUpdateStartingReceived);
        assertEquals(numUpdatesCompleted, sideUiContainer.mNumOnUiUpdateCompletedReceived);

        // Act: Resume UI updates.
        mCoordinator.resumeSideUiUpdates(SideUiId.VERTICAL_TABS);

        // Assert: The deferred auto-close is applied.
        assertFalse(mCoordinator.areSideUiUpdatesPaused(SideUiId.VERTICAL_TABS));
        verify(mSideUiObserver).onSideUiSpecsChangeStarted(eq(new SideUiSpecs(0, 0)), any());
        verify(mSideUiObserver).onSideUiSpecsChangeCompleted(eq(new SideUiSpecs(0, 0)), any());
        assertFalse(mCoordinator.isSideUiShowing(SideUiId.VERTICAL_TABS));
        assertNull(mSideUiContainerView.getParent());
        assertEquals(View.GONE, mLeftAnchorContainer.getVisibility());
        assertEquals(1, sideUiContainer.mNumOnWillAutoCloseReceived);
        assertEquals(false, sideUiContainer.mLastIsShowableOnWillAutoClose);
        assertEquals(numUpdatesCompleted + 1, sideUiContainer.mNumOnUiUpdateCompletedReceived);
        assertEquals(
                Integer.valueOf(pausedWidth),
                sideUiContainer.mLastOldReservedWidthOnUpdateCompleted);
        assertEquals(Integer.valueOf(0), sideUiContainer.mLastNewReservedWidthOnUpdateCompleted);
    }

    @Test
    public void testPauseSideUiUpdates_DoesNotQueryPausedContainerForShowableSize() {
        // Arrange: Show a container and pause its UI updates.
        var sideUiContainer =
                new TestSideUiContainer(
                        mCoordinator,
                        mSideUiContainerView,
                        SideUiId.VERTICAL_TABS,
                        AnchorSide.LEFT);
        mCoordinator.registerSideUiContainer(sideUiContainer);
        requestUiUpdate(sideUiContainer, /* suppressAnimations= */ true);
        @Px int pausedWidth = ViewUtils.dpToPx(mTestActivity, sideUiContainer.mMaxWidthDp);
        mCoordinator.pauseSideUiUpdates(SideUiId.VERTICAL_TABS);
        sideUiContainer.mLastAvailableWidth = null;
        sideUiContainer.mNumDetermineMinWidthCalls = 0;
        sideUiContainer.mNumHasContentToShowCalls = 0;
        sideUiContainer.mNumOnLayoutConstraintsUpdatedCalls = 0;

        // Act: Run UI updates, and query the showability and the expected specs.
        setWindowWidthDp(MIN_WEB_CONTENTS_WIDTH_DP + sideUiContainer.mMaxWidthDp + 100);
        requestUiUpdate(sideUiContainer, /* suppressAnimations= */ true);
        mCoordinator.canShowSideUi(SideUiId.VERTICAL_TABS);
        SideUiSpecs expectedSpecs = mCoordinator.getExpectedSideUiSpecsForTab(mTab);

        // Assert: The paused container isn't asked for its min width, showable size, or whether it
        // has content to show, isn't notified of layout constraints, and the expected specs have
        // its paused size.
        assertNull(sideUiContainer.mLastAvailableWidth);
        assertEquals(0, sideUiContainer.mNumDetermineMinWidthCalls);
        assertEquals(0, sideUiContainer.mNumHasContentToShowCalls);
        assertEquals(0, sideUiContainer.mNumOnLayoutConstraintsUpdatedCalls);
        assertEquals(pausedWidth, expectedSpecs.getReservedWidth(AnchorSide.LEFT));
        assertEquals(pausedWidth, expectedSpecs.getRenderedWidth(AnchorSide.LEFT));
        assertEquals(HeightType.TOOLBAR, expectedSpecs.getHeightType(AnchorSide.LEFT));

        // Act: Resume UI updates.
        mCoordinator.resumeSideUiUpdates(SideUiId.VERTICAL_TABS);

        // Assert: The resumed container is asked for its min width and showable size again, and
        // receives layout constraints.
        assertTrue(sideUiContainer.mNumDetermineMinWidthCalls > 0);
        assertNotNull(sideUiContainer.mLastAvailableWidth);
        assertEquals(1, sideUiContainer.mNumOnLayoutConstraintsUpdatedCalls);
    }

    @Test
    public void testPauseSideUiUpdates_OtherContainersLayOutAroundPausedSize() {
        // Arrange: Show the left container and pause its UI updates.
        var leftContainer =
                new TestSideUiContainer(
                        mCoordinator,
                        mSideUiContainerView,
                        SideUiId.VERTICAL_TABS,
                        AnchorSide.LEFT);
        View rightView = new FrameLayout(mTestActivity);
        var rightContainer =
                new TestSideUiContainer(
                        mCoordinator, rightView, SideUiId.SIDE_PANEL, AnchorSide.RIGHT);
        rightContainer.mHasContentForTabMap.put(mTab, false);
        mCoordinator.registerSideUiContainer(leftContainer);
        mCoordinator.registerSideUiContainer(rightContainer);
        requestUiUpdate(leftContainer, /* suppressAnimations= */ true);
        @Px int pausedWidth = ViewUtils.dpToPx(mTestActivity, leftContainer.mMaxWidthDp);

        mCoordinator.pauseSideUiUpdates(SideUiId.VERTICAL_TABS);
        int numLeftUpdatesCompleted = leftContainer.mNumOnUiUpdateCompletedReceived;

        // Act: Shrink the left container, and show the right container.
        leftContainer.mMaxWidthDp = 300;
        @Px int newLeftWidth = ViewUtils.dpToPx(mTestActivity, leftContainer.mMaxWidthDp);
        rightContainer.mHasContentForTabMap.put(mTab, true);
        requestUiUpdate(rightContainer, /* suppressAnimations= */ true);

        // Assert: The right container is laid out around the left container's paused width.
        @Px int minWebContentsWidth = ViewUtils.dpToPx(mTestActivity, MIN_WEB_CONTENTS_WIDTH_DP);
        assertEquals(
                Integer.valueOf(WINDOW_SIZE_PX.getWidth() - minWebContentsWidth - pausedWidth),
                rightContainer.mLastAvailableWidth);
        assertEquals(mRightAnchorContainer, rightView.getParent());
        assertEquals(
                ViewUtils.dpToPx(mTestActivity, rightContainer.mMaxWidthDp), rightView.getWidth());

        // Assert: The left container keeps its paused size.
        assertEquals(
                pausedWidth,
                mCoordinator.getCurrentSideUiSpecs().getReservedWidth(AnchorSide.LEFT));
        assertEquals(pausedWidth, mSideUiContainerView.getWidth());
        assertEquals(numLeftUpdatesCompleted, leftContainer.mNumOnUiUpdateCompletedReceived);

        // Act: Resume UI updates.
        mCoordinator.resumeSideUiUpdates(SideUiId.VERTICAL_TABS);

        // Assert: The left container is brought to the latest state, and the right container is
        // laid out around it.
        assertEquals(
                newLeftWidth,
                mCoordinator.getCurrentSideUiSpecs().getReservedWidth(AnchorSide.LEFT));
        assertEquals(newLeftWidth, mSideUiContainerView.getWidth());
        assertEquals(numLeftUpdatesCompleted + 1, leftContainer.mNumOnUiUpdateCompletedReceived);
        assertEquals(
                Integer.valueOf(pausedWidth), leftContainer.mLastOldReservedWidthOnUpdateCompleted);
        assertEquals(
                Integer.valueOf(newLeftWidth),
                leftContainer.mLastNewReservedWidthOnUpdateCompleted);
        assertEquals(
                Integer.valueOf(WINDOW_SIZE_PX.getWidth() - minWebContentsWidth - newLeftWidth),
                rightContainer.mLastAvailableWidth);
    }

    @Test
    public void testPauseSideUiUpdates_DuringTransition_FreezesAtTransitionEndState() {
        var sideUiContainer =
                new TestSideUiContainer(
                        mCoordinator,
                        mSideUiContainerView,
                        SideUiId.VERTICAL_TABS,
                        AnchorSide.LEFT);
        mCoordinator.registerSideUiContainer(sideUiContainer);

        // Arrange: Start an animated open transition and leave it in progress.
        requestUiUpdate(sideUiContainer, /* suppressAnimations= */ false);
        assertEquals(0, mCoordinator.getCurrentSideUiSpecs().getReservedWidth(AnchorSide.LEFT));

        // Act: Pause UI updates while the transition is in progress.
        mCoordinator.pauseSideUiUpdates(SideUiId.VERTICAL_TABS);

        // Assert: The transition was ended before the container was paused.
        @Px int expectedWidth = ViewUtils.dpToPx(mTestActivity, sideUiContainer.mMaxWidthDp);
        assertEquals(
                expectedWidth,
                mCoordinator.getCurrentSideUiSpecs().getReservedWidth(AnchorSide.LEFT));
        assertEquals(expectedWidth, mSideUiContainerView.getWidth());
        assertEquals(1, sideUiContainer.mNumOnUiUpdateCompletedReceived);

        // Assert: Resuming without any change doesn't update the container again.
        mCoordinator.resumeSideUiUpdates(SideUiId.VERTICAL_TABS);
        assertEquals(expectedWidth, mSideUiContainerView.getWidth());
        assertEquals(1, sideUiContainer.mNumOnUiUpdateCompletedReceived);
    }

    @Test
    public void testPauseSideUiUpdates_NotRegistered_NoOp() {
        mCoordinator.addObserver(mSideUiObserver);
        clearInvocations(mSideUiObserver);

        mCoordinator.pauseSideUiUpdates(SideUiId.VERTICAL_TABS);
        assertFalse(mCoordinator.areSideUiUpdatesPaused(SideUiId.VERTICAL_TABS));

        // Resuming a container that isn't paused doesn't run a UI update.
        mCoordinator.resumeSideUiUpdates(SideUiId.VERTICAL_TABS);
        verify(mSideUiObserver, never()).onShowableSideUisUpdated(any());
    }

    @Test
    public void testUnregisterSideUiContainer_ResumesPausedContainer() {
        // Arrange: Show a container, pause its UI updates, and hide it while it's paused.
        var sideUiContainer =
                new TestSideUiContainer(
                        mCoordinator,
                        mSideUiContainerView,
                        SideUiId.VERTICAL_TABS,
                        AnchorSide.LEFT);
        mCoordinator.registerSideUiContainer(sideUiContainer);
        requestUiUpdate(sideUiContainer, /* suppressAnimations= */ true);
        mCoordinator.pauseSideUiUpdates(SideUiId.VERTICAL_TABS);
        sideUiContainer.mHasContentForTabMap.put(mTab, false);
        requestUiUpdate(sideUiContainer, /* suppressAnimations= */ true);
        assertEquals(mLeftAnchorContainer, mSideUiContainerView.getParent());

        // Act: Unregister the container while it's paused.
        mCoordinator.unregisterSideUiContainer(sideUiContainer);

        // Assert: The container's UI updates were resumed, bringing it to the latest state before
        // it was unregistered.
        assertFalse(mCoordinator.areSideUiUpdatesPaused(SideUiId.VERTICAL_TABS));
        assertEquals(1, sideUiContainer.mNumOnWillAutoCloseReceived);
        assertNull(mSideUiContainerView.getParent());
        assertEquals(0, mCoordinator.getCurrentSideUiSpecs().getReservedWidth(AnchorSide.LEFT));
        assertNull(mCoordinator.getSideUiContainerById(SideUiId.VERTICAL_TABS));
    }

    @Test
    public void testPauseSideUiUpdates_HigherPriorityContainerLaysOutAroundPausedContainer() {
        // Arrange: Show the lower-priority right container, and pause its UI updates.
        var leftContainer =
                new TestSideUiContainer(
                        mCoordinator,
                        mSideUiContainerView,
                        SideUiId.VERTICAL_TABS,
                        AnchorSide.LEFT);
        leftContainer.mMinWidthDp = 200;
        leftContainer.mHasContentForTabMap.put(mTab, false);
        View rightView = new FrameLayout(mTestActivity);
        var rightContainer =
                new TestSideUiContainer(
                        mCoordinator, rightView, SideUiId.SIDE_PANEL, AnchorSide.RIGHT);
        mCoordinator.registerSideUiContainer(leftContainer);
        mCoordinator.registerSideUiContainer(rightContainer);
        requestUiUpdate(rightContainer, /* suppressAnimations= */ true);
        @Px int pausedWidth = ViewUtils.dpToPx(mTestActivity, rightContainer.mMaxWidthDp);
        mCoordinator.pauseSideUiUpdates(SideUiId.SIDE_PANEL);

        // Act: Show the higher-priority left container.
        leftContainer.mHasContentForTabMap.put(mTab, true);
        requestUiUpdate(leftContainer, /* suppressAnimations= */ true);

        // Assert: The left container is laid out around the right container's paused width.
        @Px int minWebContentsWidth = ViewUtils.dpToPx(mTestActivity, MIN_WEB_CONTENTS_WIDTH_DP);
        assertEquals(
                Integer.valueOf(WINDOW_SIZE_PX.getWidth() - minWebContentsWidth - pausedWidth),
                leftContainer.mLastAvailableWidth);
        assertEquals(mLeftAnchorContainer, mSideUiContainerView.getParent());

        // Act: Make the window too narrow for the left container beside the paused right container.
        setWindowWidthDp(
                MIN_WEB_CONTENTS_WIDTH_DP
                        + rightContainer.mMaxWidthDp
                        + leftContainer.mMinWidthDp
                        - 1);

        // Assert: The left container is auto-closed rather than overlapping the right container,
        // which keeps its paused size.
        assertEquals(1, leftContainer.mNumOnWillAutoCloseReceived);
        assertEquals(false, leftContainer.mLastIsShowableOnWillAutoClose);
        assertFalse(mCoordinator.canShowSideUi(SideUiId.VERTICAL_TABS));
        assertNull(mSideUiContainerView.getParent());
        assertEquals(
                pausedWidth,
                mCoordinator.getCurrentSideUiSpecs().getReservedWidth(AnchorSide.RIGHT));
        assertEquals(mRightAnchorContainer, rightView.getParent());
        assertEquals(pausedWidth, rightView.getWidth());
        assertEquals(0, rightContainer.mNumOnWillAutoCloseReceived);
    }

    @Test
    public void testPauseSideUiUpdates_UnchangedShowability_DoesNotNotifyObservers() {
        // Arrange: Show both containers.
        var leftContainer =
                new TestSideUiContainer(
                        mCoordinator,
                        mSideUiContainerView,
                        SideUiId.VERTICAL_TABS,
                        AnchorSide.LEFT);
        View rightView = new FrameLayout(mTestActivity);
        var rightContainer =
                new TestSideUiContainer(
                        mCoordinator, rightView, SideUiId.SIDE_PANEL, AnchorSide.RIGHT);
        mCoordinator.registerSideUiContainer(leftContainer);
        mCoordinator.registerSideUiContainer(rightContainer);
        requestUiUpdate(leftContainer, /* suppressAnimations= */ true);
        mCoordinator.addObserver(mSideUiObserver);
        clearInvocations(mSideUiObserver);

        // Act: Pause the lower-priority right container, which is laid out first while paused, run
        // a UI update, then resume it.
        mCoordinator.pauseSideUiUpdates(SideUiId.SIDE_PANEL);
        requestUiUpdate(leftContainer, /* suppressAnimations= */ true);
        mCoordinator.resumeSideUiUpdates(SideUiId.SIDE_PANEL);

        // Assert: Both containers stayed showable, so observers aren't notified.
        verify(mSideUiObserver, never()).onShowableSideUisUpdated(any());
    }

    @Test
    public void testPauseSideUiUpdates_KeepsTopControlsLockedUntilResumed() {
        var sideUiContainer =
                new TestSideUiContainer(
                        mCoordinator,
                        mSideUiContainerView,
                        SideUiId.VERTICAL_TABS,
                        AnchorSide.LEFT);
        mCoordinator.registerSideUiContainer(sideUiContainer);
        requestUiUpdate(sideUiContainer, /* suppressAnimations= */ true);
        assertEquals(1, mBrowserControlsVisibilityDelegate.mShowCount);

        // Act: Hide the container while it's paused.
        mCoordinator.pauseSideUiUpdates(SideUiId.VERTICAL_TABS);
        sideUiContainer.mHasContentForTabMap.put(mTab, false);
        requestUiUpdate(sideUiContainer, /* suppressAnimations= */ true);

        // Assert: The container is still showing, so top controls stay locked.
        assertTrue(mCoordinator.isSideUiShowing(SideUiId.VERTICAL_TABS));
        assertEquals(mLeftAnchorContainer, mSideUiContainerView.getParent());
        assertEquals(0, mBrowserControlsVisibilityDelegate.mReleaseCount);
        assertEquals(BrowserControlsState.SHOWN, (int) mBrowserControlsVisibilityDelegate.get());
        assertEquals(0, sideUiContainer.mNumOnWillAutoCloseReceived);

        // Act: Resume UI updates.
        mCoordinator.resumeSideUiUpdates(SideUiId.VERTICAL_TABS);

        // Assert: The container is hidden and top controls are unlocked. The resume update isn't
        // requested by the container, so it's notified of the auto-close.
        assertNull(mSideUiContainerView.getParent());
        assertEquals(1, mBrowserControlsVisibilityDelegate.mReleaseCount);
        assertEquals(BrowserControlsState.BOTH, (int) mBrowserControlsVisibilityDelegate.get());
        assertEquals(1, sideUiContainer.mNumOnWillAutoCloseReceived);
    }

    @Test
    public void testResumeSideUiUpdates_AppliesDeferredAutoRestore() {
        // Arrange: Auto-close a container by making the window too narrow, then pause it.
        var sideUiContainer =
                new TestSideUiContainer(
                        mCoordinator,
                        mSideUiContainerView,
                        SideUiId.VERTICAL_TABS,
                        AnchorSide.LEFT);
        sideUiContainer.mMinWidthDp = 200;
        mCoordinator.registerSideUiContainer(sideUiContainer);
        requestUiUpdate(sideUiContainer, /* suppressAnimations= */ true);
        setWindowWidthDp(MIN_WEB_CONTENTS_WIDTH_DP + sideUiContainer.mMinWidthDp - 1);
        assertEquals(1, sideUiContainer.mNumOnWillAutoCloseReceived);
        assertNull(mSideUiContainerView.getParent());

        mCoordinator.pauseSideUiUpdates(SideUiId.VERTICAL_TABS);

        // Act: Make the window wide enough for the container again.
        setWindowWidthDp(MIN_WEB_CONTENTS_WIDTH_DP + sideUiContainer.mMaxWidthDp + 100);

        // Assert: The container stays hidden, and the auto-restore is deferred.
        assertEquals(0, mCoordinator.getCurrentSideUiSpecs().getReservedWidth(AnchorSide.LEFT));
        assertFalse(mCoordinator.canShowSideUi(SideUiId.VERTICAL_TABS));
        assertEquals(0, sideUiContainer.mNumOnWillAutoRestoreReceived);
        assertNull(mSideUiContainerView.getParent());

        // Act: Resume UI updates.
        mCoordinator.resumeSideUiUpdates(SideUiId.VERTICAL_TABS);

        // Assert: The deferred auto-restore is applied.
        @Px int expectedWidth = ViewUtils.dpToPx(mTestActivity, sideUiContainer.mMaxWidthDp);
        assertEquals(1, sideUiContainer.mNumOnWillAutoRestoreReceived);
        assertEquals(mLeftAnchorContainer, mSideUiContainerView.getParent());
        assertEquals(expectedWidth, mSideUiContainerView.getWidth());
    }

    @Test
    public void testUpdateUi_TwoPassWidthConsumption_ShrinkAndHideOrder() {
        var leftContainer =
                createAndRegisterContainer(
                        mSideUiContainerView,
                        SideUiId.VERTICAL_TABS,
                        AnchorSide.LEFT,
                        /* minWidthDp= */ 76,
                        /* maxWidthDp= */ 240);
        var rightContainer =
                createAndRegisterContainer(
                        new FrameLayout(mTestActivity),
                        SideUiId.SIDE_PANEL,
                        AnchorSide.RIGHT,
                        /* minWidthDp= */ 212,
                        /* maxWidthDp= */ 360);
        rightContainer.mHasContentForTabMap.put(mTab, false);
        requestUiUpdate(leftContainer, /* suppressAnimations= */ true);
        rightContainer.mHasContentForTabMap.put(mTab, true);
        requestUiUpdate(rightContainer, /* suppressAnimations= */ true);
        assertEquals(0, leftContainer.mNumOnWillAutoRestoreReceived);
        assertEquals(0, rightContainer.mNumOnWillAutoRestoreReceived);

        // 1. Wide window: WebContents absorbs excess; both containers get preferred width.
        setWindowWidthDp(1200);
        assertEquals(new SideUiSpecs(240, 360), mCoordinator.getCurrentSideUiSpecs());

        // 2. Shrink low-priority container down to its minimum width first.
        setWindowWidthDp(950);
        assertEquals(new SideUiSpecs(240, 298), mCoordinator.getCurrentSideUiSpecs());
        setWindowWidthDp(864);
        assertEquals(new SideUiSpecs(240, 212), mCoordinator.getCurrentSideUiSpecs());

        // 3. Shrink high-priority container down to its minimum width before hiding low-priority.
        setWindowWidthDp(800);
        assertEquals(new SideUiSpecs(176, 212), mCoordinator.getCurrentSideUiSpecs());
        assertEquals(0, rightContainer.mNumOnWillAutoCloseReceived);
        setWindowWidthDp(700);
        assertEquals(new SideUiSpecs(76, 212), mCoordinator.getCurrentSideUiSpecs());
        assertEquals(0, rightContainer.mNumOnWillAutoCloseReceived);

        // 4. Auto-close low-priority container once both minWidths no longer fit; high-priority
        // re-expands into the freed space.
        rightContainer.mNumDetermineShowableSizeCalls = 0;
        setWindowWidthDp(699);
        assertEquals(new SideUiSpecs(240, 0), mCoordinator.getCurrentSideUiSpecs());
        assertEquals(0, rightContainer.mNumDetermineShowableSizeCalls);
        assertEquals(Integer.valueOf(0), rightContainer.mLastConstraintsAvailableWidth);
        assertEquals(1, rightContainer.mNumOnWillAutoCloseReceived);
        assertEquals(false, rightContainer.mLastIsShowableOnWillAutoClose);
        assertEquals(0, leftContainer.mNumOnWillAutoCloseReceived);

        // 5. Shrink and then auto-close high-priority container.
        setWindowWidthDp(550);
        assertEquals(new SideUiSpecs(138, 0), mCoordinator.getCurrentSideUiSpecs());
        setWindowWidthDp(487);
        assertEquals(new SideUiSpecs(0, 0), mCoordinator.getCurrentSideUiSpecs());
        assertEquals(1, leftContainer.mNumOnWillAutoCloseReceived);
        assertEquals(false, leftContainer.mLastIsShowableOnWillAutoClose);

        // 6. Widening back auto-restores both at minWidth, then full preferred width.
        setWindowWidthDp(700);
        assertEquals(new SideUiSpecs(76, 212), mCoordinator.getCurrentSideUiSpecs());
        assertEquals(1, leftContainer.mNumOnWillAutoRestoreReceived);
        assertEquals(1, rightContainer.mNumOnWillAutoRestoreReceived);
        setWindowWidthDp(1200);
        assertEquals(new SideUiSpecs(240, 360), mCoordinator.getCurrentSideUiSpecs());
    }

    @Test
    public void testUpdateUi_TwoPassWidthConsumption_OverlayDoesNotConsumeExtraFromLowPriority() {
        var leftContainer =
                createAndRegisterContainer(
                        mSideUiContainerView,
                        SideUiId.VERTICAL_TABS,
                        AnchorSide.LEFT,
                        /* minWidthDp= */ 76,
                        /* maxWidthDp= */ 76);
        leftContainer.mOverlayWidth = 164;
        createAndRegisterContainer(
                new FrameLayout(mTestActivity),
                SideUiId.SIDE_PANEL,
                AnchorSide.RIGHT,
                /* minWidthDp= */ 212,
                /* maxWidthDp= */ 360);

        setWindowWidthDp(800);
        SideUiSpecs specs = mCoordinator.getCurrentSideUiSpecs();
        assertEquals(76, specs.getReservedWidth(AnchorSide.LEFT));
        assertEquals(240, specs.getRenderedWidth(AnchorSide.LEFT));
        assertEquals(312, specs.getReservedWidth(AnchorSide.RIGHT));
    }

    @Test
    public void testCanShowSideUi_LowPriorityShowableWhenHighPriorityCanShrinkToMinWidth() {
        var leftContainer =
                createAndRegisterContainer(
                        mSideUiContainerView,
                        SideUiId.VERTICAL_TABS,
                        AnchorSide.LEFT,
                        /* minWidthDp= */ 76,
                        /* maxWidthDp= */ 240);
        var rightContainer =
                createAndRegisterContainer(
                        new FrameLayout(mTestActivity),
                        SideUiId.SIDE_PANEL,
                        AnchorSide.RIGHT,
                        /* minWidthDp= */ 212,
                        /* maxWidthDp= */ 360);
        rightContainer.mHasContentForTabMap.put(mTab, false);

        setWindowWidthDp(800);
        assertEquals(new SideUiSpecs(240, 0), mCoordinator.getCurrentSideUiSpecs());
        assertTrue(mCoordinator.canShowSideUi(SideUiId.SIDE_PANEL));

        setWindowWidthDp(699);
        assertFalse(mCoordinator.canShowSideUi(SideUiId.SIDE_PANEL));

        leftContainer.mHasContentForTabMap.put(mTab, false);
        assertTrue(mCoordinator.canShowSideUi(SideUiId.SIDE_PANEL));
    }

    @Test
    public void testUpdateUi_NullVsZeroMinWidth() {
        var leftContainer =
                createAndRegisterContainer(
                        mSideUiContainerView,
                        SideUiId.VERTICAL_TABS,
                        AnchorSide.LEFT,
                        /* minWidthDp= */ 0,
                        /* maxWidthDp= */ 240);
        createAndRegisterContainer(
                new FrameLayout(mTestActivity),
                SideUiId.SIDE_PANEL,
                AnchorSide.RIGHT,
                /* minWidthDp= */ 212,
                /* maxWidthDp= */ 360);

        // Zero minWidth is showable and reserves no minimum width, so lower-priority minWidth still
        // fits.
        setWindowWidthDp(800);
        assertTrue(mCoordinator.canShowSideUi(SideUiId.VERTICAL_TABS));
        assertTrue(mCoordinator.canShowSideUi(SideUiId.SIDE_PANEL));
        assertEquals(new SideUiSpecs(176, 212), mCoordinator.getCurrentSideUiSpecs());

        // Null minWidth marks the container unshowable even in a wide window, skips
        // determineShowableSize, notifies layout constraints with 0 available width, and leaves all
        // space to lower-priority containers.
        leftContainer.mIsUnshowable = true;
        leftContainer.mNumDetermineShowableSizeCalls = 0;
        setWindowWidthDp(800);
        assertFalse(mCoordinator.canShowSideUi(SideUiId.VERTICAL_TABS));
        assertEquals(0, leftContainer.mNumDetermineShowableSizeCalls);
        assertEquals(Integer.valueOf(0), leftContainer.mLastConstraintsAvailableWidth);
        assertEquals(new SideUiSpecs(0, 360), mCoordinator.getCurrentSideUiSpecs());
    }

    @Test
    public void testUpdateUi_NotifiesLayoutConstraintsEvenWithoutSpecsDiff() {
        var leftContainer =
                createAndRegisterContainer(
                        mSideUiContainerView,
                        SideUiId.VERTICAL_TABS,
                        AnchorSide.LEFT,
                        /* minWidthDp= */ 76,
                        /* maxWidthDp= */ 76);
        mCoordinator.addObserver(mSideUiObserver);

        // 1. Show at 76dp, then resize window while reserved width stays 76dp (empty spec diff).
        setWindowWidthDp(600);
        assertEquals(new SideUiSpecs(76, 0), mCoordinator.getCurrentSideUiSpecs());
        clearInvocations(mSideUiObserver);
        leftContainer.mNumOnLayoutConstraintsUpdatedCalls = 0;

        setWindowWidthDp(500);
        verify(mSideUiObserver, never()).onSideUiSpecsChangeStarted(any(), any());
        assertEquals(1, leftContainer.mNumOnLayoutConstraintsUpdatedCalls);
        assertEquals(Integer.valueOf(88), leftContainer.mLastConstraintsAvailableWidth);
        assertEquals(Integer.valueOf(500), leftContainer.mLastConstraintsWindowWidth);
        assertFalse(leftContainer.mLastConstraintsIsFullscreen);

        // 2. Shrink below minWidth (0dp), then enter fullscreen while still unshowable (0 -> 0
        // empty spec diff).
        setWindowWidthDp(450);
        assertEquals(new SideUiSpecs(0, 0), mCoordinator.getCurrentSideUiSpecs());
        clearInvocations(mSideUiObserver);
        leftContainer.mNumOnLayoutConstraintsUpdatedCalls = 0;
        leftContainer.mNumDetermineShowableSizeCalls = 0;
        leftContainer.mLastConstraintsAvailableWidth = null;
        leftContainer.mLastConstraintsWindowWidth = null;

        doReturn(true).when(mFullscreenManager).getPersistentFullscreenMode();
        mCoordinator.onEnterFullscreen(/* tab= */ null, /* options= */ null);
        verify(mSideUiObserver, never()).onSideUiSpecsChangeStarted(any(), any());
        assertEquals(0, leftContainer.mNumDetermineShowableSizeCalls);
        assertEquals(1, leftContainer.mNumOnLayoutConstraintsUpdatedCalls);
        assertEquals(Integer.valueOf(0), leftContainer.mLastConstraintsAvailableWidth);
        assertEquals(Integer.valueOf(450), leftContainer.mLastConstraintsWindowWidth);
        assertTrue(leftContainer.mLastConstraintsIsFullscreen);
    }

    private TestSideUiContainer createAndRegisterContainer(
            View view,
            @SideUiId int sideUiId,
            @AnchorSide int anchorSide,
            int minWidthDp,
            int maxWidthDp) {
        var container = new TestSideUiContainer(mCoordinator, view, sideUiId, anchorSide);
        container.mMinWidthDp = minWidthDp;
        container.mMaxWidthDp = maxWidthDp;
        mCoordinator.registerSideUiContainer(container);
        return container;
    }

    private void requestUiUpdate(SideUiContainer sideUiContainer, boolean suppressAnimations) {
        mCoordinator.updateUi(
                new UiUpdateRequest(
                        sideUiContainer.getSideUiId(),
                        suppressAnimations,
                        UpdateReason.SIDE_UI_REQUEST));
    }

    private void setWindowWidthDp(int windowWidthDp) {
        RuntimeEnvironment.setQualifiers("w" + windowWidthDp + "dp-h1080dp-mdpi");
        mCoordinator.onConfigurationChanged(new Configuration());
    }
}
