// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.compositor.overlays.strip;

import static org.chromium.build.NullUtil.assertNonNull;
import static org.chromium.build.NullUtil.assumeNonNull;
import static org.chromium.chrome.browser.compositor.overlays.strip.StripLayoutUtils.ANIM_TAB_MOVE_MS;
import static org.chromium.chrome.browser.compositor.overlays.strip.StripLayoutUtils.INVALID_TIME;
import static org.chromium.chrome.browser.compositor.overlays.strip.StripLayoutUtils.MAX_TAB_WIDTH_DP;
import static org.chromium.chrome.browser.compositor.overlays.strip.StripLayoutUtils.PINNED_TAB_WIDTH_DP;
import static org.chromium.chrome.browser.compositor.overlays.strip.StripLayoutUtils.TAB_OVERLAP_WIDTH_DP;
import static org.chromium.chrome.browser.compositor.overlays.strip.StripLayoutUtils.getButtonTouchTargetSizeDp;
import static org.chromium.chrome.browser.compositor.overlays.strip.StripLayoutUtils.getDimensionDp;
import static org.chromium.chrome.browser.tasks.tab_management.TabUiThemeUtil.FOLIO_FOOT_LENGTH_DP;

import android.animation.Animator;
import android.animation.Animator.AnimatorListener;
import android.animation.AnimatorListenerAdapter;
import android.animation.AnimatorSet;
import android.annotation.SuppressLint;
import android.content.Context;
import android.content.res.Resources;
import android.graphics.Color;
import android.graphics.PointF;
import android.graphics.Rect;
import android.graphics.RectF;
import android.os.Handler;
import android.os.Looper;
import android.os.Message;
import android.os.SystemClock;
import android.text.format.DateUtils;
import android.util.TypedValue;
import android.view.MotionEvent;
import android.view.View;

import androidx.annotation.ColorInt;
import androidx.annotation.ColorRes;
import androidx.annotation.IntDef;
import androidx.annotation.StringRes;
import androidx.annotation.VisibleForTesting;
import androidx.core.view.ViewCompat;

import org.chromium.base.DeviceInfo;
import org.chromium.base.MathUtils;
import org.chromium.base.ResettersForTesting;
import org.chromium.base.Token;
import org.chromium.base.metrics.RecordHistogram;
import org.chromium.base.metrics.RecordUserAction;
import org.chromium.base.supplier.MonotonicObservableSupplier;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.SettableNonNullObservableSupplier;
import org.chromium.base.supplier.SettableNullableObservableSupplier;
import org.chromium.build.annotations.Contract;
import org.chromium.build.annotations.EnsuresNonNullIf;
import org.chromium.build.annotations.MonotonicNonNull;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.bookmarks.TabBookmarker;
import org.chromium.chrome.browser.collaboration.CollaborationServiceFactory;
import org.chromium.chrome.browser.compositor.LayerTitleCache;
import org.chromium.chrome.browser.compositor.layouts.LayoutManagerHost;
import org.chromium.chrome.browser.compositor.layouts.LayoutManagerImpl;
import org.chromium.chrome.browser.compositor.layouts.LayoutRenderHost;
import org.chromium.chrome.browser.compositor.layouts.LayoutUpdateHost;
import org.chromium.chrome.browser.compositor.layouts.components.CompositorButton;
import org.chromium.chrome.browser.compositor.layouts.components.CompositorButton.ButtonType;
import org.chromium.chrome.browser.compositor.layouts.components.TintedCompositorButton;
import org.chromium.chrome.browser.compositor.overlays.strip.StripLayoutGroupTitle.StripLayoutGroupTitleDelegate;
import org.chromium.chrome.browser.compositor.overlays.strip.StripLayoutView.StripLayoutViewOnAccessibilityFocusHandler;
import org.chromium.chrome.browser.compositor.overlays.strip.StripLayoutView.StripLayoutViewOnClickHandler;
import org.chromium.chrome.browser.compositor.overlays.strip.StripLayoutView.StripLayoutViewOnKeyboardFocusHandler;
import org.chromium.chrome.browser.compositor.overlays.strip.StripLayoutView.StripLayoutViewOnLongClickHandler;
import org.chromium.chrome.browser.compositor.overlays.strip.StripTabModelActionListener.ActionType;
import org.chromium.chrome.browser.compositor.overlays.strip.TabContextMenuCoordinator.AnchorInfo;
import org.chromium.chrome.browser.compositor.overlays.strip.TabContextMenuCoordinator.TabStripLayoutType;
import org.chromium.chrome.browser.compositor.overlays.strip.TabLoadTracker.TabLoadTrackerCallback;
import org.chromium.chrome.browser.compositor.overlays.strip.TabStripIphController.IphType;
import org.chromium.chrome.browser.compositor.overlays.strip.reorder.ReorderDelegate;
import org.chromium.chrome.browser.compositor.overlays.strip.reorder.ReorderDelegate.ReorderType;
import org.chromium.chrome.browser.compositor.overlays.strip.reorder.ReorderDelegate.StripUpdateDelegate;
import org.chromium.chrome.browser.compositor.overlays.strip.reorder.TabStripDragHandler;
import org.chromium.chrome.browser.contextual_tasks.ContextualTasksUtils;
import org.chromium.chrome.browser.data_sharing.DataSharingServiceFactory;
import org.chromium.chrome.browser.data_sharing.DataSharingTabManager;
import org.chromium.chrome.browser.feature_engagement.TrackerFactory;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.glic.GlicEnabling;
import org.chromium.chrome.browser.glic.GlicUtils;
import org.chromium.chrome.browser.layouts.SceneOverlay;
import org.chromium.chrome.browser.layouts.animation.CompositorAnimationHandler;
import org.chromium.chrome.browser.layouts.animation.CompositorAnimator;
import org.chromium.chrome.browser.layouts.components.VirtualView;
import org.chromium.chrome.browser.multiwindow.MultiInstanceManager;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.share.ShareDelegate;
import org.chromium.chrome.browser.tab.MediaState;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabId;
import org.chromium.chrome.browser.tab.TabLaunchType;
import org.chromium.chrome.browser.tab.TabUtils;
import org.chromium.chrome.browser.tab_group_sync.TabGroupSyncServiceFactory;
import org.chromium.chrome.browser.tab_ui.ActionConfirmationManager;
import org.chromium.chrome.browser.tabmodel.NextTabSelectionUtil;
import org.chromium.chrome.browser.tabmodel.TabClosingSource;
import org.chromium.chrome.browser.tabmodel.TabClosureParams;
import org.chromium.chrome.browser.tabmodel.TabClosureParamsUtils;
import org.chromium.chrome.browser.tabmodel.TabCreator;
import org.chromium.chrome.browser.tabmodel.TabCreatorUtil;
import org.chromium.chrome.browser.tabmodel.TabGroupColorUtils;
import org.chromium.chrome.browser.tabmodel.TabGroupMergeNotificationType;
import org.chromium.chrome.browser.tabmodel.TabGroupObserver;
import org.chromium.chrome.browser.tabmodel.TabGroupTitleUtils;
import org.chromium.chrome.browser.tabmodel.TabGroupUtils.TabGroupCreationCallback;
import org.chromium.chrome.browser.tabmodel.TabList;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.tabmodel.TabModelObserver;
import org.chromium.chrome.browser.tabmodel.TabModelUtils;
import org.chromium.chrome.browser.tabmodel.TabRemover;
import org.chromium.chrome.browser.tasks.tab_management.GroupSharedState;
import org.chromium.chrome.browser.tasks.tab_management.HoverCardView;
import org.chromium.chrome.browser.tasks.tab_management.TabGroupHoverCardView;
import org.chromium.chrome.browser.tasks.tab_management.TabGroupListBottomSheetCoordinator;
import org.chromium.chrome.browser.tasks.tab_management.TabGroupListBottomSheetCoordinatorFactory;
import org.chromium.chrome.browser.tasks.tab_management.TabHoverCardView;
import org.chromium.chrome.browser.tasks.tab_management.TabListNotificationHandler;
import org.chromium.chrome.browser.tasks.tab_management.TabMultiSelectHelper;
import org.chromium.chrome.browser.tasks.tab_management.TabShareUtils;
import org.chromium.chrome.browser.tasks.tab_management.TabUiUtils;
import org.chromium.chrome.browser.tasks.tab_management.labels.TabBubbler;
import org.chromium.chrome.browser.tasks.tab_management.labels.TabCardLabelData;
import org.chromium.chrome.browser.ui.messages.snackbar.SnackbarManager;
import org.chromium.chrome.browser.ui.vertical_tabs.VerticalTabUtils;
import org.chromium.chrome.browser.user_education.UserEducationHelper;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController;
import org.chromium.components.browser_ui.styles.ChromeColors;
import org.chromium.components.collaboration.CollaborationService;
import org.chromium.components.data_sharing.DataSharingService;
import org.chromium.components.data_sharing.GroupData;
import org.chromium.components.feature_engagement.Tracker;
import org.chromium.components.split_tabs.SplitTabId;
import org.chromium.components.split_tabs.SplitTabVisualData;
import org.chromium.components.tab_group_sync.LocalTabGroupId;
import org.chromium.components.tab_group_sync.SavedTabGroup;
import org.chromium.components.tab_group_sync.TabGroupSyncService;
import org.chromium.components.tab_group_sync.TriggerSource;
import org.chromium.components.tab_groups.TabGroupColorId;
import org.chromium.components.tab_groups.TabGroupId;
import org.chromium.components.tabs.TabAlert;
import org.chromium.content_public.browser.LoadUrlParams;
import org.chromium.ui.accessibility.AccessibilityState;
import org.chromium.ui.base.ActivityResultTracker;
import org.chromium.ui.base.LocalizationUtils;
import org.chromium.ui.base.PageTransition;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.ui.util.MotionEventUtils;
import org.chromium.ui.util.StyleUtils;
import org.chromium.ui.widget.RectProvider;
import org.chromium.url.GURL;

import java.util.ArrayList;
import java.util.Arrays;
import java.util.Collection;
import java.util.Collections;
import java.util.HashSet;
import java.util.Iterator;
import java.util.List;
import java.util.Map;
import java.util.Objects;
import java.util.Set;
import java.util.function.BooleanSupplier;
import java.util.function.Supplier;

/**
 * This class handles managing the positions and behavior of all tabs in a tab strip. It is
 * responsible for both responding to UI input events and model change notifications, adjusting and
 * animating the tab strip as required.
 *
 * <p>The stacking and visual behavior is driven by setting a {@link StripStacker}.
 */
@NullMarked
public class StripLayoutHelper
        implements StripLayoutGroupTitleDelegate,
                StripLayoutViewOnClickHandler,
                StripLayoutViewOnKeyboardFocusHandler,
                StripLayoutViewOnAccessibilityFocusHandler,
                StripLayoutViewOnLongClickHandler,
                StripUpdateDelegate,
                AnimationHost,
                TabListNotificationHandler {
    // Animation/Timer Constants
    private static final int SPINNER_UPDATE_DELAY_MS = 66;
    // Degrees per millisecond.
    private static final float SPINNER_DPMS = 0.33f;
    private static final int ANIM_TAB_CREATED_MS = 150;
    private static final int ANIM_TAB_CLOSED_MS = 150;
    private static final int ANIM_TAB_RESIZE_MS = 200;
    private static final int ANIM_TAB_DRAW_X_MS = 250;
    private static final int ANIM_BUTTONS_FADE_MS = 150;

    // Fade constants.
    static final float NO_BUTTON_FADE_OPAQUE_WIDTH_DP = 8;
    static final float NO_BUTTON_FADE_GRADIENT_WIDTH_DP = 52;
    static final float BUTTON_FADE_GRADIENT_SHORT_WIDTH_DP = 24;
    static final float BUTTON_FADE_GRADIENT_LONG_WIDTH_DP = 32;

    // Visibility Constants
    private static final float BUTTON_BACKGROUND_Y_OFFSET_DP = 3.f;
    private static final float TAB_SEARCH_BUTTON_Y_OFFSET_DP = 2.f;
    // The gap between the tab search button and the first tab, and the start offset on desktop
    // density. It matches the gap between the button and the toolbar:
    // strip height (40) - button height (32) - y offset (2).
    private static final float TAB_SEARCH_BUTTON_GAP_DP = 6.f;

    // Desired spacing between new tab button and tabs when tab strip is not full.
    private static final float DESIRED_PADDING_BETWEEN_NEW_TAB_BUTTON_AND_TABS = 2.f;
    static final float FADE_FULL_OPACITY_THRESHOLD_DP = 24.f;

    private static final int MESSAGE_UPDATE_SPINNER = 1;
    private static final int MESSAGE_HOVER_CARD = 2;
    private static final long TAB_SWITCH_METRICS_MAX_ALLOWED_SCROLL_INTERVAL =
            DateUtils.MINUTE_IN_MILLIS;

    // Reorder Drag Threshold Constants
    private static final float INITIATE_REORDER_DRAG_THRESHOLD = 30.f;

    // Scrolling constants.
    @VisibleForTesting static final int SCROLL_SPEED_FACTOR = 40;

    // Histogram Constants
    private static final String PLACEHOLDER_LEFTOVER_TABS_HISTOGRAM_NAME =
            "Android.TabStrip.PlaceholderStripLeftoverTabsCount";
    private static final String PLACEHOLDER_TABS_CREATED_DURING_RESTORE_HISTOGRAM_NAME =
            "Android.TabStrip.PlaceholderStripTabsCreatedDuringRestoreCount";
    private static final String PLACEHOLDER_TABS_NEEDED_DURING_RESTORE_HISTOGRAM_NAME =
            "Android.TabStrip.PlaceholderStripTabsNeededDuringRestoreCount";
    private static final String PLACEHOLDER_VISIBLE_DURATION_HISTOGRAM_NAME =
            "Android.TabStrip.PlaceholderStripVisibleDuration";

    @VisibleForTesting
    static final String NULL_TAB_HOVER_CARD_VIEW_SHOW_DELAYED_HISTOGRAM_NAME =
            "Android.TabStrip.NullTabHoverCardView.ShowDelayed";

    private static final int SHOW_HOVER_CARD_WITHOUT_DELAY_TIME_BUFFER = 300;

    // An observer that is notified of changes to a {@link TabModel} object.
    private final TabGroupObserver mTabGroupObserver =
            new TabGroupObserver() {
                @Override
                public void willMoveTabGroup(TabGroupId tabGroupId) {
                    mMovingGroup = true;
                }

                @Override
                public void onTabGroupMoved(
                        TabGroupId tabGroupId, int tabModelOldIndex, int tabModelNewIndex) {
                    mMovingGroup = false;

                    // Additionally rebuild the StripLayoutTabs here as well. This was previously
                    // maintained by #tabMoved, but the old/new indices that are provided are
                    // different with Tab Collections enabled.
                    rebuildStripTabs(/* deferAnimations= */ true);
                    rebuildStripViewsAfterMove();
                }

                @Override
                public void didMergeTabToGroup(Tab movedTab, boolean isDestinationTab) {
                    // TODO(crbug.com/375047646): Investigate kicking off animations here.
                    TabGroupId tabGroupId = movedTab.getTabGroupId();
                    assumeNonNull(tabGroupId);
                    updateGroupTextAndSharedState(tabGroupId);
                    onTabMergeToOrMoveOutOfGroup();

                    // Tab merging should not automatically expand a collapsed tab group. If the
                    // target group is collapsed, the tab being merged should also be collapsed.
                    StripLayoutGroupTitle groupTitle = findGroupTitle(tabGroupId);
                    if (groupTitle != null) {
                        updateTabCollapsed(
                                findTabById(movedTab.getId()), groupTitle.isCollapsed(), false);
                    }
                }

                @Override
                public void didMoveTabOutOfGroup(Tab movedTab, TabGroupId oldTabGroupId) {
                    updateGroupTextAndSharedState(oldTabGroupId);
                    TabGroupId groupIdToHide = mGroupIdToHideSupplier.get();
                    // TODO(crbug.com/430514194): There is a strong possibility this is never true
                    // as didRemoveTabGroup is invoked before this and would make groupIdToHide
                    // null.
                    boolean removedHiddenLastTabInGroup =
                            oldTabGroupId.equals(groupIdToHide)
                                    && mModel != null
                                    && !mModel.containsTabGroup(oldTabGroupId);

                    // Skip if the rebuild will be handled elsewhere after reaching a "proper" tab
                    // state, such as confirming the group deletion.
                    if (!removedHiddenLastTabInGroup) {
                        onTabMergeToOrMoveOutOfGroup();
                    }

                    // Expand the tab if necessary.
                    StripLayoutTab tab = findTabById(movedTab.getId());
                    if (tab != null && tab.isCollapsed()) {
                        updateTabCollapsed(tab, false, false);
                        finishAnimationsAndCloseDyingTabs();
                        computeAndUpdateTabWidth(/* animate= */ true, /* deferAnimations= */ false);
                    }
                }

                @Override
                public void didMoveWithinGroup(
                        Tab movedTab, int tabModelOldIndex, int tabModelNewIndex) {
                    updateGroupAccessibilityDescription(findGroupTitle(movedTab.getTabGroupId()));
                }

                @Override
                public void onTabGroupCreated(TabGroupId tabGroupId) {
                    rebuildStripViews();
                }

                @Override
                public void didChangeTabGroupTitle(
                        TabGroupId tabGroupId, @Nullable String newTitle) {
                    updateGroupTextAndSharedState(tabGroupId);
                    mRenderHost.requestRender();
                }

                @Override
                public void didChangeTabGroupColor(
                        TabGroupId tabGroupId, @TabGroupColorId int newColor) {
                    updateGroupTitleTint(findGroupTitle(tabGroupId), newColor);
                }

                @Override
                public void didChangeTabGroupCollapsed(
                        TabGroupId tabGroupId, boolean isCollapsed, boolean animate) {
                    final StripLayoutGroupTitle groupTitle = findGroupTitle(tabGroupId);
                    if (groupTitle == null) return;

                    updateTabGroupCollapsed(groupTitle, isCollapsed, animate);
                }

                @Override
                public void willCloseTabGroup(TabGroupId tabGroupId, boolean isHiding) {
                    onWillCloseView(StripLayoutUtils.findGroupTitle(mStripGroupTitles, tabGroupId));
                }

                @Override
                public void didRemoveTabGroup(
                        TabGroupId oldTabGroupId, @DidRemoveTabGroupReason int removalReason) {
                    StripLayoutGroupTitle groupTitle = findGroupTitle(oldTabGroupId);
                    if (groupTitle == null || groupTitle.isDying()) {
                        clearClosingGroupTitleState(oldTabGroupId);
                    } else {
                        mClosingGroupTitles.add(groupTitle);
                        requestCloseAnimations();
                    }

                    // Dismiss the iph text bubble when the synced tab group is unsynced.
                    if (oldTabGroupId.equals(mLastSyncedGroupIdForIph)) {
                        dismissTabStripSyncIph();
                    }
                    onWillCloseView(
                            StripLayoutUtils.findGroupTitle(mStripGroupTitles, oldTabGroupId));
                }
            };

    private final TabModelObserver mTabModelObserver =
            new TabModelObserver() {
                @Override
                public void onTabsSelectionChanged() {
                    if (mModel == null || mStripTabs.length == 0) return;
                    for (StripLayoutTab stripTab : mStripTabs) {
                        mTabDelegate.setIsTabMultiSelected(
                                stripTab, mModel.isTabMultiSelected(stripTab.getTabId()));
                        setAccessibilityDescription(stripTab, getTabById(stripTab.getTabId()));
                        if (stripTab.isKeyboardFocused()) {
                            ViewCompat.setAccessibilityPaneTitle(
                                    mControlContainer, stripTab.getAccessibilityDescription());
                        }
                    }
                    mUpdateHost.requestUpdate();
                }

                @Override
                public void didChangePinState(Tab tab) {
                    boolean isPinned = tab.getIsPinned();
                    StripLayoutTab stripTab = findTabById(tab.getId());
                    assumeNonNull(stripTab);
                    stripTab.setIsPinned(isPinned);
                    mPinnedTabsBoundarySupplier.set(getPinnedTabsBoundary());
                    setAccessibilityDescription(stripTab, tab);

                    // Compute each view's ideal position to get ready for the tab move animation
                    // below.
                    computeIdealViewPositions();

                    // Foreground the pinned/unpinned tab to start animation.
                    stripTab.setIsForegrounded(/* isForegrounded= */ true);
                    List<Animator> pinnedAnimations =
                            computeAndUpdateTabWidth(
                                    /* animate= */ true, /* deferAnimations= */ true);
                    assumeNonNull(pinnedAnimations);

                    // Animate the moving tab to the pinned boundary. Normally we animate from drawX
                    // to idealX, but if the first unpinned slot is off-screen, a newly unpinned tab
                    // would “fly” toward the strip start. To make it appear to fly into the
                    // unpinned section instead, animate offsetX toward the absolute pinned
                    // boundary.
                    float startOffsetX = stripTab.getDrawX() - stripTab.getIdealX();
                    float endOffsetX =
                            isPinned ? 0f : getPinnedTabsBoundary() - stripTab.getIdealX();
                    pinnedAnimations.add(
                            CompositorAnimator.ofFloatProperty(
                                    mUpdateHost.getAnimationHandler(),
                                    stripTab,
                                    StripLayoutView.X_OFFSET,
                                    startOffsetX,
                                    endOffsetX,
                                    ANIM_TAB_MOVE_MS));

                    // Only set the tab container to opaque if the tab is actually changing
                    // position. This prevents the divider from hiding and unhiding due to the
                    // change in container opacity, avoiding unnecessary visual flickers for
                    // tab dividers.
                    if (startOffsetX != 0 || endOffsetX != 0) {
                        mTabDelegate.setIsTabNonDragReordering(
                                stripTab,
                                /* isNonDragReordering= */ !stripTab.getIsActivated()
                                        && !stripTab.getIsMultiSelected());
                    }

                    queueAnimations(
                            pinnedAnimations,
                            new AnimatorListenerAdapter() {
                                @Override
                                public void onAnimationEnd(Animator animation) {
                                    stripTab.setIsForegrounded(/* isForegrounded= */ false);
                                    mTabDelegate.setIsTabNonDragReordering(
                                            stripTab, /* isNonDragReordering= */ false);
                                    stripTab.setOffsetX(0f);
                                }
                            });

                    if (isPinned) {
                        recordPinnedOnlyTabStripUserAction();
                    }
                }

                @Override
                public void willUndoTabClosure(List<Tab> tabs, boolean isAllTabs) {
                    finishAnimations();
                }

                @Override
                public void onSplitTabAdded(
                        SplitTabId splitId, List<Tab> tabs, SplitTabVisualData visualData) {
                    onSplitTabStateChanged(tabs);
                }

                @Override
                public void onSplitTabRemoved(SplitTabId splitId, List<Tab> tabs) {
                    onSplitTabStateChanged(tabs);
                }
            };

    public interface TrailingButtonDelegate {
        /** Returns true if the trailing button context menu is showing. */
        boolean isMenuShowing();

        /** Dismisses the trailing button context menu if it is showing. */
        void dismissContextMenu();

        /**
         * Fades out trailing buttons.
         *
         * @param visible Whether the buttons should be made visible (true) or hidden (false).
         */
        void fadeCompositorButtons(boolean visible);

        /** Returns true if the Glic button is currently visible. */
        boolean isGlicButtonVisible();

        /** Returns true if the Glic UI is currently visible (e.g. panel is open). */
        boolean isGlicUiVisible();

        /** Returns the Glic button compositor instance. */
        @Nullable TintedCompositorButton getGlicButton();
    }

    public interface LeadingButtonDelegate {
        /** Called when the tab search button is clicked. */
        void onTabSearchClicked();
    }

    // External influences
    private final SceneOverlay mSceneOverlay;
    private final TrailingButtonDelegate mTrailingButtonDelegate;
    private final LeadingButtonDelegate mLeadingButtonDelegate;
    private final LayoutUpdateHost mUpdateHost;
    private final LayoutRenderHost mRenderHost;
    private final LayoutManagerHost mManagerHost;
    private final WindowAndroid mWindowAndroid;

    // Set after native initialization
    private @MonotonicNonNull TabModel mModel;
    private @MonotonicNonNull TabCreator mTabCreator;
    private @MonotonicNonNull TabStripIphController mTabStripIphController; // IPH on tab strip.

    // Set when StripLayoutHelperManager's mLayerTitleCacheSupplier gets a value
    private @MonotonicNonNull LayerTitleCache mLayerTitleCache;

    private final BottomSheetController mBottomSheetController;
    private final MonotonicObservableSupplier<ShareDelegate> mShareDelegateSupplier;
    private final Supplier<TabBookmarker> mTabBookmarkerSupplier;

    private final TabGroupListBottomSheetCoordinatorFactory
            mTabGroupListBottomSheetCoordinatorFactory;

    // Internal State
    private StripLayoutView[] mStripViews = new StripLayoutView[0];
    private StripLayoutTab[] mStripTabs = new StripLayoutTab[0];
    private StripLayoutTab[] mStripTabsToRender = new StripLayoutTab[0];
    private StripLayoutGroupTitle[] mStripGroupTitles = new StripLayoutGroupTitle[0];
    private StripLayoutGroupTitle[] mStripGroupTitlesToRender = new StripLayoutGroupTitle[0];
    private @Nullable StripLayoutTab mTabAtPositionForTesting;
    private final StripTabEventHandler mStripTabEventHandler = new StripTabEventHandler();
    private final TabLoadTrackerCallback mTabLoadTrackerHost = new TabLoadTrackerCallbackImpl();
    private final RectF mTouchableRect = new RectF();

    // Delegates that manage different functions for the tab strip.
    private final ActionConfirmationManager mActionConfirmationManager;
    private final StripStacker mStripStacker = new ScrollingStripStacker();
    private final ScrollDelegate mScrollDelegate;
    private ReorderDelegate mReorderDelegate = new ReorderDelegate();

    // Common state used for animations on the strip triggered by independent actions including and
    // not limited to tab closure, tab creation/selection, and tab reordering. Not intended to be
    // used for hover actions. Consider using setAndStartRunningAnimator() to set and start this
    // animator.
    private @Nullable Animator mRunningAnimator;
    private final List<Animator> mQueuedAnimators = new ArrayList<>();

    private boolean mCloseAnimationsRequested;
    private final Set<StripLayoutTab> mClosingTabs = new HashSet<>();
    private final Set<StripLayoutGroupTitle> mClosingGroupTitles = new HashSet<>();

    private final TintedCompositorButton mNewTabButton;
    private final TintedCompositorButton mTabSearchButton;
    // The SystemClock.uptimeMillis() timestamp of the most recent user interaction with the new
    // tab button, consumed when the resulting tab is added to record interaction-to-new-tab
    // latency.
    private @Nullable Long mLastNtbInteractionTimeMs;

    // Layout Constants
    private final float mNewTabButtonWidth;

    // All views are overlapped by TAB_OVERLAP_WIDTH_DP. Group titles do not need to be overlapped
    // by this much, so we offset the drawX.
    private final float mGroupTitleDrawXOffset;
    // The effective overlap width for group titles. This is the "true" overlap width, but adjusted
    // to account for the start offset above.
    private final float mGroupTitleOverlapWidth;

    // Strip State
    /**
     * The {@link Supplier} for the width of a tab based on the number of tabs and the available
     * space on the tab strip. Constricted by minimum tab width and MAX_TAB_WIDTH_DP.
     */
    private final SettableNonNullObservableSupplier<Float> mCachedTabWidthSupplier =
            ObservableSuppliers.createNonNull(0f);

    private final SettableNonNullObservableSupplier<Float> mPinnedTabsBoundarySupplier =
            ObservableSuppliers.createNonNull(0f);

    // Multi-selection helper
    private final TabMultiSelectHelper mMultiSelectHelper;

    // Reorder State
    private boolean mMovingGroup;

    // Close State
    private boolean mPendingMouseTabClosure;
    // If closing the end-most tab via precision pointer, that tab's properties are stored here.
    // These properties are used to determine how to resize the strip such that the preceding tab's
    // close button moves to where the closing tab's close button was, if possible.
    private @Nullable Float mClosingEndMostTabDrawX;
    private @Nullable Float mClosingEndMostTabWidth;

    // Tab switch efficiency
    private @Nullable Long mTabScrollStartTime;
    private @Nullable Long mMostRecentTabScroll;

    // UI State
    private float mWidth;
    private float mHeight;
    private long mLastSpinnerUpdate;
    // TODO(crbug.com/501549791): Consider simplifying/merging some of the logic for the left/right
    //  paddings/fades/margins.
    // The margins on the tab strip used when positioning tabs. Tabs within these margins are not
    // touchable, but other strip widgets (e.g new tab button) could be.
    private float mLeftMargin;
    private float mRightMargin;
    private float mLeftFadeOpaqueWidth;
    private float mLeftFadeGradientWidth;
    private float mLeftFadeWidth;
    private float mRightFadeOpaqueWidth;
    private float mRightFadeGradientWidth;
    private float mRightFadeWidth;
    // Padding regions on the edges of the strip where strip touch events are blocked. Different
    // from margins, no strip widgets should be drawn within the padding regions.
    private float mLeftPadding;
    private float mRightPadding;
    private float mTopPadding;

    // New tab button with tab strip end padding
    private final float mButtonSideFadePadding;
    private final float mFixedEndPadding;
    private float mReservedEndMargin;
    private float mReservedStartMargin;

    private final boolean mIncognito;
    private boolean mSelected;
    private boolean mIsFirstLayoutPass;
    // Whether tab strip scrolling is in progress
    private boolean mIsStripScrollInProgress;

    private final Context mContext;

    // Animation states. True while the relevant animations are running, and false otherwise.
    private boolean mTabResizeAnimRunning;

    // TabModel info available before the tab state is actually initialized. Determined from frozen
    // tab metadata.
    private boolean mTabStateInitialized;
    private boolean mPlaceholderStripReady;
    private boolean mSelectedOnStartup;
    private boolean mCreatedTabOnStartup;
    private boolean mActiveTabReplaced;
    private int mTabCountOnStartup;
    private int mActiveTabIndexOnStartup;
    private int mCurrentPlaceholderIndex;

    private long mPlaceholderCreationTime;
    private int mTabsCreatedDuringRestore;
    private int mPlaceholdersNeededDuringRestore;

    // View initially interacted with at the start of a motion event that does not immediately, but
    // may eventually, trigger reorder mode. The first case is dragging a tab with the mouse,
    // without first long-pressing. The second case is a long-press triggering a view's context
    // menu, where we'll delay reorder (and dismissing the context menu) until a drag threshold has
    // been reached.
    private @Nullable StripLayoutView mDelayedReorderView;

    // View with a close button that is currently being pressed.
    private @Nullable StripLayoutTab mTabWithCloseButtonPressed;

    // X-position of the initial interaction with the view above. If the user drags a certain
    // distance away from this initial position, the context menu (if any) will be dismissed, and
    // we'll enter reorder mode.
    private float mDelayedReorderInitialX;

    // Tab Drag and Drop state to hold clicked tab being dragged.
    private final View mControlContainer;
    private final @Nullable TabStripDragHandler mTabStripDragHandler;

    // Tab hover state.
    private @Nullable StripLayoutTab mLastHoveredTab;
    private @Nullable StripLayoutGroupTitle mLastHoveredGroupTitle;
    private @Nullable TabHoverCardView mTabHoverCardView;
    private @Nullable TabGroupHoverCardView mTabGroupHoverCardView;
    private long mLastHoverCardExitTime;

    // Tab Group Sync.
    private @Nullable TabGroupId mLastSyncedGroupIdForIph;
    private final Supplier<Boolean> mTabStripVisibleSupplier;

    // Tab group delete dialog.
    private final SettableNullableObservableSupplier<TabGroupId> mGroupIdToHideSupplier =
            ObservableSuppliers.createNullable();

    // Tab group context menu.
    // Set when showTabGroupContextMenu is called for the first time.
    private @MonotonicNonNull TabGroupContextMenuCoordinator mTabGroupContextMenuCoordinator;

    // Tab context menu.
    private final MultiInstanceManager mMultiInstanceManager;
    private final @Nullable BooleanSupplier mCanActivateTabLayoutToggleMenuSupplier;
    // Set when showTabContextMenu is called for the first time.
    private @MonotonicNonNull TabContextMenuCoordinator mTabContextMenuCoordinator;
    // This is used to show the iph highlight when triggering the context menu via long-press.
    private boolean mWasVerticalTabsIphShowingOnDown;
    private @MonotonicNonNull TabGroupListBottomSheetCoordinator
            mTabGroupListBottomSheetCoordinator;
    // Set when the context menu triggered by a gesture on empty strip space is shown for the first
    // time.
    private @MonotonicNonNull TabStripContextMenuCoordinator mTabStripContextMenuCoordinator;
    private final SnackbarManager mSnackbarManager;
    private final @Nullable ActivityResultTracker mActivityResultTracker;

    // Tab group share.
    // These are set if shouldEnableGroupSharing() is true.
    private @MonotonicNonNull DataSharingService mDataSharingService;
    private @MonotonicNonNull CollaborationService mCollaborationService;

    private final DataSharingTabManager mDataSharingTabManager;
    private DataSharingService.@Nullable Observer mDataSharingObserver;
    private @Nullable TabGroupSyncService mTabGroupSyncService;
    private TabGroupSyncService.@Nullable Observer mTabGroupSyncObserver;

    private final List<QueuedIph> mQueuedIphList = new ArrayList<>();

    private final StripLayoutTabDelegate mTabDelegate;
    private @Nullable TabUnderlineManager mTabUnderlineManager;
    private TabUnderlineManager.@Nullable Observer mTabUnderlineObserver;

    // Pinned tabs.
    private boolean mIsPinnedOnlyStripRecorded;

    // Link drag and drop indicator.
    private boolean mLinkDropIndicatorVisible;
    private float mLinkDropIndicatorXDp;

    @FunctionalInterface
    interface QueuedIph {
        boolean attemptToShow();
    }

    @IntDef({
        NewTabSource.BUTTON,
        NewTabSource.EMPTY_SPACE_CONTEXT_MENU,
    })
    private @interface NewTabSource {
        int BUTTON = 0;
        int EMPTY_SPACE_CONTEXT_MENU = 1;
    }

    /**
     * Creates an instance of the {@link StripLayoutHelper}.
     *
     * @param context The current Android {@link Context}.
     * @param sceneOverlay The {@link SceneOverlay} to use.
     * @param trailingButtonDelegate A delegate to communicate with the trailing buttons
     *     coordinator.
     * @param leadingButtonDelegate A delegate to communicate with the leading buttons.
     * @param managerHost The parent {@link LayoutManagerHost}.
     * @param updateHost The parent {@link LayoutUpdateHost}.
     * @param renderHost The {@link LayoutRenderHost}.
     * @param incognito Whether or not this tab strip is incognito.
     * @param tabStripDragHandler The {@link TabStripDragHandler} instance to initiate drag and
     *     drop.
     * @param controlContainerView The {@link View} passed to {@link TabStripDragHandler} for drag
     *     and drop.
     * @param windowAndroid The {@link WindowAndroid} instance to access Activity.
     * @param actionConfirmationManager The {@link ActionConfirmationManager} for group actions.
     * @param dataSharingTabManager The {@link DataSharingTabManager} for shared groups.
     * @param tabStripVisibleSupplier Supplier of the boolean indicating whether the tab strip is
     *     visible. The tab strip can be hidden due to the tab switcher being displayed or the
     *     window width is less than 600dp.
     * @param bottomSheetController The {@link BottomSheetController} used to show bottom sheets.
     * @param multiInstanceManager The {@link MultiInstanceManager} used to move tabs to other
     *     windows.
     * @param shareDelegateSupplier Supplies {@link ShareDelegate} to share tab URLs.
     * @param tabBookmarkerSupplier Supplies {@link TabBookmarker} to add/edit bookmarks.
     * @param tabGroupListBottomSheetCoordinatorFactory The factory used to create the {@link
     *     TabGroupListBottomSheetCoordinator}.
     * @param snackbarManager The {@link SnackbarManager} used to show snackbar UI.
     * @param activityResultTracker The {@link ActivityResultTracker}.
     * @param canActivateTabLayoutToggleMenuSupplier Whether the tab layout toggle menu can open.
     */
    public StripLayoutHelper(
            Context context,
            SceneOverlay sceneOverlay,
            TrailingButtonDelegate trailingButtonDelegate,
            LeadingButtonDelegate leadingButtonDelegate,
            LayoutManagerHost managerHost,
            LayoutUpdateHost updateHost,
            LayoutRenderHost renderHost,
            boolean incognito,
            @Nullable TabStripDragHandler tabStripDragHandler,
            View controlContainerView,
            WindowAndroid windowAndroid,
            ActionConfirmationManager actionConfirmationManager,
            DataSharingTabManager dataSharingTabManager,
            Supplier<Boolean> tabStripVisibleSupplier,
            BottomSheetController bottomSheetController,
            MultiInstanceManager multiInstanceManager,
            MonotonicObservableSupplier<ShareDelegate> shareDelegateSupplier,
            Supplier<TabBookmarker> tabBookmarkerSupplier,
            TabGroupListBottomSheetCoordinatorFactory tabGroupListBottomSheetCoordinatorFactory,
            SnackbarManager snackbarManager,
            @Nullable ActivityResultTracker activityResultTracker,
            @Nullable BooleanSupplier canActivateTabLayoutToggleMenuSupplier) {
        mContext = context;
        mIncognito = incognito;
        mGroupTitleDrawXOffset = TAB_OVERLAP_WIDTH_DP - FOLIO_FOOT_LENGTH_DP;
        mGroupTitleOverlapWidth = FOLIO_FOOT_LENGTH_DP - mGroupTitleDrawXOffset;
        mNewTabButtonWidth = getDimensionDp(context, R.dimen.tab_strip_button_bg_size);
        mControlContainer = controlContainerView;
        mTabStripDragHandler = tabStripDragHandler;
        mWindowAndroid = windowAndroid;
        mLastHoverCardExitTime = INVALID_TIME;
        mTabStripVisibleSupplier = tabStripVisibleSupplier;
        mDataSharingTabManager = dataSharingTabManager;
        mBottomSheetController = bottomSheetController;
        mMultiInstanceManager = multiInstanceManager;
        mCanActivateTabLayoutToggleMenuSupplier = canActivateTabLayoutToggleMenuSupplier;
        mShareDelegateSupplier = shareDelegateSupplier;
        mTabBookmarkerSupplier = tabBookmarkerSupplier;
        mTabGroupListBottomSheetCoordinatorFactory = tabGroupListBottomSheetCoordinatorFactory;
        mSnackbarManager = snackbarManager;
        mActivityResultTracker = activityResultTracker;
        mScrollDelegate = new ScrollDelegate(context);

        Resources res = context.getResources();
        mTabSearchButton = createTabSearchButton(context, incognito, res);

        // Use toolbar menu button padding to align NTB with menu button.
        float buttonEndPadding =
                res.getDimension(R.dimen.button_end_padding) / res.getDisplayMetrics().density;
        mButtonSideFadePadding = buttonEndPadding;
        mFixedEndPadding = buttonEndPadding;
        mReservedEndMargin = mFixedEndPadding + mNewTabButtonWidth;
        updateFades(/* stripButtonsTouchTargetSize= */ 0);
        updateMargins(false);

        mSceneOverlay = sceneOverlay;
        mTrailingButtonDelegate = trailingButtonDelegate;
        mLeadingButtonDelegate = leadingButtonDelegate;
        mManagerHost = managerHost;
        mUpdateHost = updateHost;
        mRenderHost = renderHost;

        // Set new tab button background resource.
        mNewTabButton =
                new TintedCompositorButton(
                        context,
                        incognito,
                        ButtonType.NEW_TAB,
                        null,
                        mNewTabButtonWidth,
                        mNewTabButtonWidth,
                        mControlContainer::setTooltipText,
                        /* clickHandler= */ this,
                        /* keyboardFocusHandler= */ this,
                        R.drawable.ic_new_tab_button,
                        R.drawable.bg_circle_tab_strip_button,
                        getButtonClickSlopDp(context),
                        /* hasLongClickAction= */ true);
        mNewTabButton.setOnLongClickHandler(this);

        @ColorRes
        int iconTintRes = incognito ? R.color.modern_white : R.color.default_icon_color_tint_list;
        @ColorRes
        int bgTintRes =
                incognito
                        ? R.color.tab_strip_ntb_bg_incognito_tint_list
                        : R.color.tab_strip_ntb_bg_tint_list;
        mNewTabButton.setTint(context.getColor(iconTintRes));
        mNewTabButton.setBackgroundTint(context.getColorStateList(bgTintRes));

        // y-offset  = lowered tab container + (tab container size - bg size)/2 -
        // Tab title y-offset = 2 + (38 - 32)/2 - 2 = 3dp
        mNewTabButton.setDrawY(BUTTON_BACKGROUND_Y_OFFSET_DP);
        mNewTabButton.setAccessibilityDescription(
                incognito
                        ? res.getString(R.string.accessibility_toolbar_btn_new_incognito_tab)
                        : res.getString(R.string.accessibility_toolbar_btn_new_tab));

        mActionConfirmationManager = actionConfirmationManager;
        mGroupIdToHideSupplier.addSyncObserverAndPostIfNonNull(
                (newIdToHide) -> {
                    // If a close animation is pending or running, we'll just rebuild after the
                    // close animation completes. Doing so now can hit a NPE on a closed tab still
                    // in mStripTabs or clobber the active close animations.
                    //
                    // We can reach this state if the group title is temporarily removed during the
                    // confirmation dialog, and then the closure is confirmed.
                    if (!hasPendingOrRunningCloseAnimations()) rebuildStripViews();
                });

        if (!mIncognito
                && (GlicEnabling.isEnabledByFlags()
                        || ContextualTasksUtils.isContextualTasksUiEnabled())) {
            mTabUnderlineManager = new TabUnderlineManager(windowAndroid);
            mTabUnderlineObserver =
                    new TabUnderlineManager.Observer() {
                        @Override
                        public void onIndicatorStateChanged(int tabId, boolean isActive) {
                            setTabUnderline(tabId, isActive);
                        }

                        @Override
                        public void onResetAnimationCycle(int tabId) {
                            resetTabUnderlineAnimationCycle(tabId);
                        }
                    };
            mTabUnderlineManager.addObserver(mTabUnderlineObserver);
        }

        mIsFirstLayoutPass = true;

        mMultiSelectHelper = new TabMultiSelectHelper(this::selectTabById);
        mTabDelegate = new StripLayoutTabDelegate(mUpdateHost);
    }

    /** Cleans up internal state. An instance should not be used after this method is called. */
    @SuppressWarnings("NullAway")
    public void destroy() {
        mStripTabEventHandler.removeCallbacksAndMessages(null);
        for (StripLayoutGroupTitle groupTitle : mStripGroupTitles) {
            groupTitle.setTabBubbler(null);
        }
        mLastHoveredTab = null;
        mLastHoveredGroupTitle = null;
        if (mTabHoverCardView != null) {
            mTabHoverCardView.destroy();
            mTabHoverCardView = null;
        }
        if (mTabGroupHoverCardView != null) {
            mTabGroupHoverCardView.destroy();
            mTabGroupHoverCardView = null;
        }
        if (mDataSharingService != null) {
            mDataSharingService.removeObserver(mDataSharingObserver);
            mDataSharingService = null;
        }
        if (mModel != null) {
            mModel.removeTabGroupObserver(mTabGroupObserver);
            mModel.removeObserver(mTabModelObserver);
            mModel = null;
        }
        if (mTabGroupContextMenuCoordinator != null) {
            mTabGroupContextMenuCoordinator.destroy();
            mTabGroupContextMenuCoordinator = null;
        }
        if (mTabGroupSyncService != null) {
            mTabGroupSyncService.removeObserver(mTabGroupSyncObserver);
            mTabGroupSyncService = null;
        }
        if (mTabContextMenuCoordinator != null) {
            mTabContextMenuCoordinator.dismiss();
            mTabContextMenuCoordinator = null;
        }
        if (mTabGroupListBottomSheetCoordinator != null) {
            mTabGroupListBottomSheetCoordinator.destroy();
            mTabGroupListBottomSheetCoordinator = null;
        }
        if (mTabStripContextMenuCoordinator != null) {
            mTabStripContextMenuCoordinator.destroy();
            mTabStripContextMenuCoordinator = null;
        }
        if (mTabUnderlineManager != null) {
            if (mTabUnderlineObserver != null) {
                mTabUnderlineManager.removeObserver(mTabUnderlineObserver);
                mTabUnderlineObserver = null;
            }
            mTabUnderlineManager.destroy();
            mTabUnderlineManager = null;
        }
    }

    private TintedCompositorButton createTabSearchButton(
            Context context, boolean incognito, Resources res) {
        boolean useDesktopDensity = StyleUtils.shouldApplyDesktopDensity();
        float width =
                ChromeFeatureList.sTabSearchForDesktop.isEnabled()
                        ? getDimensionDp(
                                context,
                                useDesktopDensity
                                        ? R.dimen.tab_strip_button_bg_size
                                        : R.dimen.tab_search_button_bg_width_tablet)
                        : 0.f;
        float height = getDimensionDp(context, R.dimen.tab_strip_button_bg_size);
        int backgroundRes =
                useDesktopDensity
                        ? R.drawable.bg_square_rounded_tab_strip_button
                        : R.drawable.bg_square_rounded_tab_strip_button_tablet;
        TintedCompositorButton button =
                new TintedCompositorButton(
                        context,
                        incognito,
                        ButtonType.TAB_SEARCH,
                        /* parentView= */ null,
                        width,
                        height,
                        mControlContainer::setTooltipText,
                        /* clickHandler= */ this,
                        /* keyboardFocusHandler= */ this,
                        R.drawable.ic_manage_search_16dp,
                        backgroundRes,
                        // The touch target is set by updateTabSearchButton().
                        /* clickSlopDp= */ 0.f);

        // Set an off-color background for the tab search button to distinguish it in the strip.
        // Note that if this is not set, it will match the color of the background around it.
        button.setBackgroundAlwaysVisible(true);
        @ColorRes
        int bgTintRes =
                incognito
                        ? R.color.tab_strip_tsb_bg_incognito_tint_list
                        : R.color.tab_strip_tsb_bg_tint_list;
        button.setBackgroundTint(context.getColorStateList(bgTintRes));

        button.setTint(ChromeColors.getPrimaryIconTint(context, incognito).getDefaultColor());
        button.setDrawY(TAB_SEARCH_BUTTON_Y_OFFSET_DP);
        button.setAccessibilityDescription(
                res.getString(R.string.accessibility_search_loupe_tooltip_text));
        button.setVisible(ChromeFeatureList.sTabSearchForDesktop.isEnabled());
        return button;
    }

    /**
     * Returns the start offset for the tab search button. On desktop density, the button has no
     * horizontal touch-target slop, so add an explicit offset to keep it inset from the start edge.
     */
    private float getTabSearchButtonStartOffsetDp() {
        return StyleUtils.shouldApplyDesktopDensity() ? TAB_SEARCH_BUTTON_GAP_DP : 0.f;
    }

    /**
     * Returns how far the tab search button's touch target extends past each side of the drawn
     * button, so the target is the strip button touch target size. The button is drawn this far
     * from the start of the strip (plus any desktop start offset).
     */
    private float getTabSearchButtonSlopDp() {
        return (getButtonTouchTargetSizeDp(mContext) - mTabSearchButton.getWidth()) / 2.f;
    }

    /**
     * Positions the tab search button and sets its touch target. Horizontally the target is the
     * strip button touch target size, centered on the button. Vertically it is the full strip
     * height, except on desktop density where it stays the height of the button. The target is in
     * strip coordinates, which include the top padding.
     */
    private void updateTabSearchButton() {
        mTabSearchButton.setVisible(mTabSearchButton.getWidth() > 0.f);
        if (!mTabSearchButton.isVisible()) return;

        float startOffset = getTabSearchButtonStartOffsetDp();
        float slop = getTabSearchButtonSlopDp();
        if (LocalizationUtils.isLayoutRtl()) {
            mTabSearchButton.setDrawX(
                    mWidth - mRightPadding - startOffset - slop - mTabSearchButton.getWidth());
        } else {
            mTabSearchButton.setDrawX(mLeftPadding + startOffset + slop);
        }

        float topSlop = 0.f;
        float bottomSlop = 0.f;
        if (!StyleUtils.shouldApplyDesktopDensity()) {
            topSlop = mTabSearchButton.getDrawY();
            bottomSlop = mHeight - mTabSearchButton.getDrawY() - mTabSearchButton.getHeight();
        }
        mTabSearchButton.setTouchTargetInsets(
                -slop, mTopPadding - topSlop, -slop, -mTopPadding - bottomSlop);
    }

    /**
     * Get a list of virtual views for accessibility.
     *
     * @param views A List to populate with virtual views.
     */
    public void getVirtualViews(List<VirtualView> views) {
        if (mTabSearchButton.isVisible()) {
            mTabSearchButton.getVirtualViews(views);
        }
        for (int i = 0; i < mStripViews.length; i++) {
            final StripLayoutView view = mStripViews[i];
            view.getVirtualViews(views);
        }
        if (mNewTabButton.isVisible()) mNewTabButton.getVirtualViews(views);
    }

    /**
     * Get the touchable area within the strip, presented as a {@link RectF}, where (0,0) is the
     * top-left point of the StripLayoutHelper. The area will include the tabs, but not the new tab
     * button.
     */
    RectF getTouchableRect() {
        return mTouchableRect;
    }

    /** Returns the visually ordered list of visible {@link StripLayoutTab}s. */
    public StripLayoutTab[] getStripLayoutTabsToRender() {
        return mStripTabsToRender;
    }

    /** Returns the visually ordered list of visible {@link StripLayoutGroupTitle}s. */
    public StripLayoutGroupTitle[] getStripLayoutGroupTitlesToRender() {
        return mStripGroupTitlesToRender;
    }

    /**
     * Returns a {@link TintedCompositorButton} that represents the positioning of the new tab
     * button.
     */
    public TintedCompositorButton getNewTabButton() {
        return mNewTabButton;
    }

    /**
     * Returns a {@link TintedCompositorButton} that represents the positioning of the tab search
     * button.
     */
    public TintedCompositorButton getTabSearchButton() {
        return mTabSearchButton;
    }

    /** Returns the total effective width of pinned tabs. */
    protected float getTotalPinnedTabsWidth() {
        float effectivePinnedTabWidth = PINNED_TAB_WIDTH_DP - TAB_OVERLAP_WIDTH_DP;
        float width = 0.f;
        for (StripLayoutTab tab : mStripTabs) {
            if (!tab.getIsPinned()) break;
            if (isLiveTab(tab)) {
                width += effectivePinnedTabWidth + tab.getTrailingMargin();
            }
        }
        return width == 0.f ? 0.f : width + mScrollDelegate.getReorderStartMargin();
    }

    /** Returns the pinned tabs boundary on tab strip. */
    private float getPinnedTabsBoundary() {
        boolean isRtl = LocalizationUtils.isLayoutRtl();
        return getStartPositionForStripViews()
                + (isRtl ? -getTotalPinnedTabsWidth() : getTotalPinnedTabsWidth());
    }

    /** Returns the visual offset to be applied to the new tab button. */
    protected float getNewTabButtonVisualOffset() {
        boolean isRtl = LocalizationUtils.isLayoutRtl();
        float newTabButtonTouchTargetOffset;
        if (isTabStripFull()) {
            newTabButtonTouchTargetOffset = 0;
        } else {
            newTabButtonTouchTargetOffset = getNtbVisualOffsetHorizontal();
        }
        return isRtl ? newTabButtonTouchTargetOffset : -newTabButtonTouchTargetOffset;
    }

    /**
     * Returns whether the tab strip is full by checking whether tab width has decreased to fit more
     * tabs.
     */
    private boolean isTabStripFull() {
        return getUnpinnedTabWidth() < MAX_TAB_WIDTH_DP;
    }

    private static float getButtonClickSlopDp(Context context) {
        return (getButtonTouchTargetSizeDp(context)
                        - getDimensionDp(context, R.dimen.tab_strip_button_bg_size))
                / 2;
    }

    private float getNewTabButtonWithStripButtonPadding() {
        return StyleUtils.shouldApplyDesktopDensity()
                ? getDimensionDp(mContext, R.dimen.tab_strip_ntb_with_strip_button_padding_desktop)
                : getDimensionDp(mContext, R.dimen.tab_strip_ntb_with_strip_button_padding);
    }

    /**
     * Determine how far to shift new tab button icon visually towards the tab in order to achieve
     * the desired spacing between new tab button and tabs when tab strip is not full.
     *
     * @return Visual offset of new tab button icon.
     */
    protected float getNtbVisualOffsetHorizontal() {
        return Math.max(
                (getButtonTouchTargetSizeDp(mContext) - mNewTabButtonWidth) / 2
                        - DESIRED_PADDING_BETWEEN_NEW_TAB_BUTTON_AND_TABS,
                0);
    }

    /** Returns the opacity to use for the fade on the left side of the tab strip. */
    public float getLeftFadeOpacity() {
        return getFadeOpacity(true);
    }

    /** Returns the opacity to use for the fade on the right side of the tab strip. */
    public float getRightFadeOpacity() {
        return getFadeOpacity(false);
    }

    /**
     * When the {@link ScrollingStripStacker} is being used, a fade is shown at the left and right
     * edges to indicate there is tab strip content off screen. As the scroll position approaches
     * the edge of the screen, the fade opacity is lowered.
     *
     * @param isLeft Whether the opacity for the left or right side should be returned.
     * @return The opacity to use for the fade.
     */
    private float getFadeOpacity(boolean isLeft) {
        // If there isn’t enough room to show even a single unpinned tab (pinned-only strip), force
        // show the end edge fade, because the end fade is used to mask the cut-off tab area so it
        // doesn't appear under the NTB.
        boolean rtl = LocalizationUtils.isLayoutRtl();
        boolean isEndFade = rtl ? isLeft : !isLeft;
        if (doPinnedTabsOccupyEntireVisibleArea() && isEndFade) return 1.f;

        float edgeOffset = mScrollDelegate.getEdgeOffset(isLeft);

        // Force start fade to be fully opaque when pinned tabs exist so the first unpinned divider
        // doesn't show through during scrolling.
        boolean shouldForceStartFadeOpacity = !isEndFade && getTotalPinnedTabsWidth() > 0;
        if (edgeOffset <= 0.f) {
            return 0.f;
        } else if (edgeOffset >= FADE_FULL_OPACITY_THRESHOLD_DP || shouldForceStartFadeOpacity) {
            return 1.f;
        } else {
            return edgeOffset / FADE_FULL_OPACITY_THRESHOLD_DP;
        }
    }

    /**
     * Returns the gradient width of the left fade layer. When a button is visible on this side (LTR
     * for Tab Search button, RTL for trailing buttons), it returns the button-side gradient width
     * to ensure a sharper fade transition. Otherwise, it returns the standard edge fade gradient
     * width.
     */
    public float getLeftFadeGradientWidth() {
        return mLeftFadeGradientWidth;
    }

    /**
     * Returns the gradient width of the right fade layer. When a button is visible on this side
     * (RTL for Tab Search button, LTR for trailing buttons), it returns the button-side gradient
     * width to ensure a sharper fade transition. Otherwise, it returns the standard edge fade
     * gradient width.
     */
    public float getRightFadeGradientWidth() {
        return mRightFadeGradientWidth;
    }

    /**
     * Returns the opaque width of the left fade layer. When a button is visible on this side (LTR
     * for Tab Search button, RTL for trailing buttons), the opaque width covers the button's touch
     * target and a padding buffer to prevent scrolling tabs from showing behind the button.
     * Otherwise, it covers the standard margin width.
     */
    public float getLeftFadeOpaqueWidth() {
        return mLeftFadeOpaqueWidth;
    }

    /**
     * Returns the opaque width of the right fade layer. When a button is visible on this side (RTL
     * for Tab Search button, LTR for trailing buttons), the opaque width covers the button's touch
     * target and a padding buffer to prevent scrolling tabs from showing behind the button.
     * Otherwise, it covers the standard margin width.
     */
    public float getRightFadeOpaqueWidth() {
        return mRightFadeOpaqueWidth;
    }

    float getLeftFadeWidthForTesting() {
        return mLeftFadeWidth;
    }

    float getRightFadeWidthForTesting() {
        return mRightFadeWidth;
    }

    private boolean doPinnedTabsOccupyEntireVisibleArea() {
        // Return false if tab strip is still initializing and `mWidth` is 0.
        if (mWidth == 0) return false;
        return getStripWidthForResizing() - getTotalPinnedTabsWidth()
                < mCachedTabWidthSupplier.get();
    }

    /**
     * Returns the strip's current scroll offset. It's a 1-D vector on the X axis under the dynamic
     * coordinate system used by {@link ScrollDelegate}.
     */
    float getScrollOffset() {
        return mScrollDelegate.getScrollOffset();
    }

    /** Returns the left bound of the tab strip. */
    float getLeftBound() {
        return mLeftPadding;
    }

    /** Returns the right bound of the tab strip. */
    float getRightBound() {
        return mWidth - mRightPadding;
    }

    /** Returns the visible left bound of the tab strip. Accounts for the opaque fade region. */
    float getVisibleLeftBound() {
        return getLeftBound() + mLeftFadeOpaqueWidth;
    }

    /** Returns the visible right bound of the tab strip. Accounts for the opaque fade region. */
    float getVisibleRightBound() {
        return getRightBound() - mRightFadeOpaqueWidth;
    }

    /** Returns the fully visible left bound of the tab strip. Accounts for the fade region. */
    float getFullyVisibleLeftBound() {
        return getLeftBound() + mLeftFadeWidth;
    }

    /** Returns the fully visible right bound of the tab strip. Accounts for the fade region. */
    float getFullyVisibleRightBound() {
        return getRightBound() - mRightFadeWidth;
    }

    /**
     * Returns the visible left bound of the tab strip for unpinned views. Pinned views begin at
     * {@code mLeftPadding} and remain fixed (do not scroll), while unpinned views scroll and are
     * positioned after the pinned tabs.
     *
     * @return the visible left bound of the tab strip for unpinned views.
     */
    float getFullyVisibleLeftUnpinnedBound() {
        float leftPinnedTabsWidth =
                (LocalizationUtils.isLayoutRtl() ? 0.f : getTotalPinnedTabsWidth());
        return getFullyVisibleLeftBound() + leftPinnedTabsWidth;
    }

    /**
     * See {@link #getFullyVisibleLeftUnpinnedBound}.
     *
     * @return the visible right bound of the tab strip for unpinned views.
     */
    float getFullyVisibleRightUnpinnedBound() {
        float rightPinnedTabsWidth =
                (LocalizationUtils.isLayoutRtl() ? getTotalPinnedTabsWidth() : 0.f);
        return getFullyVisibleRightBound() - rightPinnedTabsWidth;
    }

    /** Returns tab strip's visible left padding accounting for pinned tab background. */
    protected float getLeftPaddingToDraw() {
        return mLeftPadding + (LocalizationUtils.isLayoutRtl() ? 0.f : getTotalPinnedTabsWidth());
    }

    /** Returns tab strip's visible right padding accounting for pinned tab background. */
    protected float getRightPaddingToDraw() {
        return mRightPadding + (LocalizationUtils.isLayoutRtl() ? getTotalPinnedTabsWidth() : 0.f);
    }

    /**
     * @param trailingButtonsTouchTargetSize The combined touch target size of all the visible
     *     trailing buttons.
     */
    public void updateEndMarginForStripButtons(float trailingButtonsTouchTargetSize) {
        // When there are no trailing buttons visible, we add strip end padding here.
        // When there are trailing buttons visible, the strip end padding will be included in the
        // visible button(s) touch target, so just add padding between NTB and visible button(s)
        // here.
        float padding =
                trailingButtonsTouchTargetSize > 0
                        ? getNewTabButtonWithStripButtonPadding()
                        : mFixedEndPadding;
        mReservedEndMargin = trailingButtonsTouchTargetSize + mNewTabButtonWidth + padding;

        updateFades(trailingButtonsTouchTargetSize);
        updateMargins(true);
    }

    private void updateMargins(boolean recalculateTabWidth) {
        // Reserve space for the tab search button if it is visible at the start of the strip.
        // The first tab's container, and its touch target, start FOLIO_FOOT_LENGTH_DP after the
        // start of the tab. Place the tab so its container is TAB_SEARCH_BUTTON_GAP_DP from the
        // drawn button, the same gap the button has to the toolbar. The button's corner radius
        // plus the gap equals the tab's foot length, so the gap stays even around the corner.
        // This keeps the drawn gap, rather than the gap between touch targets, at 6dp: on tablets
        // the button's touch target extends past the drawn button, leaving 2dp to the tab's touch
        // target. On desktop both gaps are 6dp, as before.
        if (mTabSearchButton.isVisible()) {
            float buttonEnd =
                    getTabSearchButtonStartOffsetDp()
                            + getTabSearchButtonSlopDp()
                            + mTabSearchButton.getWidth();
            mReservedStartMargin = buttonEnd + TAB_SEARCH_BUTTON_GAP_DP - FOLIO_FOOT_LENGTH_DP;
        } else {
            mReservedStartMargin = 0.f;
        }
        if (LocalizationUtils.isLayoutRtl()) {
            mLeftMargin = mReservedEndMargin + mLeftPadding;
            mRightMargin = mReservedStartMargin + mRightPadding;
        } else {
            mLeftMargin = mReservedStartMargin + mLeftPadding;
            mRightMargin = mReservedEndMargin + mRightPadding;
        }
        if (recalculateTabWidth) {
            finishAnimationsAndCloseDyingTabs();
            computeAndUpdateTabWidth(/* animate= */ false, /* deferAnimations= */ false);
        }
    }

    private void updateFades(float stripButtonsTouchTargetSize) {
        float startFadeOpaqueWidth;
        float startFadeGradientWidth;
        if (mTabSearchButton.isVisible()) {
            startFadeOpaqueWidth =
                    getTabSearchButtonStartOffsetDp()
                            + getButtonTouchTargetSizeDp(mContext)
                            + mButtonSideFadePadding;
            startFadeGradientWidth = BUTTON_FADE_GRADIENT_SHORT_WIDTH_DP;
        } else {
            startFadeOpaqueWidth = NO_BUTTON_FADE_OPAQUE_WIDTH_DP;
            startFadeGradientWidth = NO_BUTTON_FADE_GRADIENT_WIDTH_DP;
        }
        float endFadeOpaqueWidth = mReservedEndMargin + mButtonSideFadePadding;
        float endFadeGradientWidth =
                stripButtonsTouchTargetSize > 0
                        ? BUTTON_FADE_GRADIENT_LONG_WIDTH_DP
                        : BUTTON_FADE_GRADIENT_SHORT_WIDTH_DP;

        if (LocalizationUtils.isLayoutRtl()) {
            mRightFadeOpaqueWidth = startFadeOpaqueWidth;
            mRightFadeGradientWidth = startFadeGradientWidth;
            mRightFadeWidth = mRightFadeOpaqueWidth + mRightFadeGradientWidth;

            mLeftFadeOpaqueWidth = endFadeOpaqueWidth;
            mLeftFadeGradientWidth = endFadeGradientWidth;
            mLeftFadeWidth = mLeftFadeOpaqueWidth + mLeftFadeGradientWidth;
        } else {
            mLeftFadeOpaqueWidth = startFadeOpaqueWidth;
            mLeftFadeGradientWidth = startFadeGradientWidth;
            mLeftFadeWidth = mLeftFadeOpaqueWidth + mLeftFadeGradientWidth;

            mRightFadeOpaqueWidth = endFadeOpaqueWidth;
            mRightFadeGradientWidth = endFadeGradientWidth;
            mRightFadeWidth = mRightFadeOpaqueWidth + mRightFadeGradientWidth;
        }
    }

    /**
     * Updates the size of the virtual tab strip, making the tabs resize and move accordingly.
     *
     * @param width The new available width.
     * @param height The new height this stack should be.
     * @param orientationChanged Whether the screen orientation was changed.
     * @param time The current time of the app in ms.
     * @param leftPadding The new left padding.
     * @param rightPadding The new right padding.
     * @param topPadding The new top padding.
     */
    public void onSizeChanged(
            float width,
            float height,
            boolean orientationChanged,
            long time,
            float leftPadding,
            float rightPadding,
            float topPadding) {
        if (mWidth == width
                && mHeight == height
                && leftPadding == mLeftPadding
                && rightPadding == mRightPadding
                && topPadding == mTopPadding) {
            return;
        }

        StripLayoutTab activeTab = getActiveStripTab();
        boolean wasActiveTabVisible = activeTab != null && activeTab.isVisible();
        boolean recalculateTabWidth =
                mWidth != width || mLeftPadding != leftPadding || mRightPadding != rightPadding;

        mWidth = width;
        mHeight = height;
        mLeftPadding = leftPadding;
        mRightPadding = rightPadding;
        boolean topPaddingChanged = topPadding != mTopPadding;
        mTopPadding = topPadding;

        for (int i = 0; i < mStripViews.length; i++) {
            final StripLayoutView view = mStripViews[i];
            if (topPaddingChanged) {
                view.setTouchTargetInsets(null, mTopPadding, null, -mTopPadding);
            }
            view.setHeight(mHeight);
        }

        if (topPaddingChanged) {
            mNewTabButton.setTouchTargetInsets(null, mTopPadding, null, -mTopPadding);
        }

        updateTabSearchButton();
        updateMargins(recalculateTabWidth);
        if (mStripViews.length > 0) mUpdateHost.requestUpdate();

        // Dismiss iph on orientation change, as its position might become incorrect.
        dismissTabStripSyncIph();

        if ((orientationChanged && wasActiveTabVisible) || !mTabStateInitialized) {
            bringActiveTabToVisibleArea(time, mTabStateInitialized);
        }

        recordPinnedOnlyTabStripUserAction();
    }

    /**
     * Notify the a title has changed.
     *
     * @param tabId The id of the tab that has changed.
     * @param title The new title.
     */
    public void tabTitleChanged(int tabId, String title) {
        Tab tab = getTabById(tabId);
        if (tab != null) setAccessibilityDescription(findTabById(tabId), title, tab.isHidden());
    }

    /**
     * Sets the {@link TabModel} that this {@link StripLayoutHelper} will visually represent and
     * access for tab group state.
     *
     * @param model The {@link TabModel} to visually represent.
     * @param tabCreator The {@link TabCreator}, used to create new tabs.
     * @param tabStateInitialized Whether the tab model's tab state is fully initialized after
     *     startup or not.
     */
    public void setTabModel(TabModel model, TabCreator tabCreator, boolean tabStateInitialized) {
        if (mModel == model) return;
        if (mModel != null) {
            mModel.removeTabGroupObserver(mTabGroupObserver);
        }
        mModel = model;
        mTabCreator = tabCreator;
        mTabStateInitialized = tabStateInitialized;
        // If the tabs are still restoring and the refactoring experiment is enabled, we'll create a
        // placeholder strip. This means we don't need to call rebuildStripTabs() to generate "real"
        // strip tabs.
        if (!mTabStateInitialized) {
            // If the placeholder strip is ready, replace the matching placeholders for the tabs
            // that have already been restored.
            mSelectedOnStartup = mModel.isActiveModel();
            if (mPlaceholderStripReady) replacePlaceholdersForRestoredTabs();
        } else {
            RecordHistogram.deprecatedRecordMediumTimesHistogram(
                    PLACEHOLDER_VISIBLE_DURATION_HISTOGRAM_NAME, 0L);

            rebuildStripTabs(/* deferAnimations= */ false);
            registerTabsWithUnderlineManager();
            finishAnimationsAndCloseDyingTabs();
            computeAndUpdateTabWidth(/* animate= */ false, /* deferAnimations= */ false);
        }
        if (getActiveTabId() != Tab.INVALID_TAB_ID) {
            tabSelected(LayoutManagerImpl.time(), getActiveTabId(), Tab.INVALID_TAB_ID);
        }
        mModel.addObserver(mTabModelObserver);
        mModel.addTabGroupObserver(mTabGroupObserver);

        Profile profile = mModel.getProfile();
        mReorderDelegate.initialize(
                /* animationHost= */ this,
                /* stripUpdateDelegate= */ this,
                mModel,
                mScrollDelegate,
                mTabStripDragHandler,
                mActionConfirmationManager,
                mCachedTabWidthSupplier,
                mPinnedTabsBoundarySupplier,
                mGroupIdToHideSupplier,
                mControlContainer);

        if (profile != null && !profile.isOffTheRecord()) {
            mTabGroupSyncService = TabGroupSyncServiceFactory.getForProfile(profile);
        }

        // Note that profile could be null for incognito if there are no incognito tabs. The
        // DataSharingObserver is added before tabs and groups are created on tab strip, so we can
        // listen to collaboration change as soon as the tab strip is initialized.
        // TODO(crbug.com/380511640) Use SharedGroupObserver instead of DataSharingObserver.
        if (shouldEnableGroupSharing()) {
            mDataSharingService = DataSharingServiceFactory.getForProfile(assumeNonNull(profile));
            mCollaborationService = CollaborationServiceFactory.getForProfile(profile);
            mTabGroupSyncObserver =
                    new TabGroupSyncService.Observer() {
                        @Override
                        public void onTabGroupLocalIdChanged(
                                String syncTabGroupId, @Nullable LocalTabGroupId localTabGroupId) {
                            if (localTabGroupId == null) return;

                            // The group title can be null in split-screen since the sync service
                            // notifies both screens of a group localId change, but only one screen
                            // contains the group.

                            @Nullable StripLayoutGroupTitle groupTitle =
                                    findGroupTitle(localTabGroupId.tabGroupId);
                            if (groupTitle == null) return;

                            updateSharedTabGroupIfNeeded(groupTitle);
                        }

                        @Override
                        public void onTabGroupUpdated(
                                SavedTabGroup group, @TriggerSource int source) {
                            if (group == null || group.localId == null) return;
                            GroupData groupData =
                                    mCollaborationService.getGroupData(group.collaborationId);
                            StripLayoutGroupTitle groupTitle =
                                    StripLayoutUtils.findGroupTitle(
                                            mStripGroupTitles, group.localId.tabGroupId);
                            updateOrClearSharedState(groupData, groupTitle);
                        }
                    };
            mTabGroupSyncService.addObserver(mTabGroupSyncObserver);
            mDataSharingObserver =
                    new DataSharingService.Observer() {
                        @Override
                        public void onGroupChanged(GroupData groupData) {
                            if (mTabGroupSyncService == null) return;
                            updateOrClearSharedState(groupData, mTabGroupSyncService);
                        }

                        @Override
                        public void onGroupAdded(GroupData groupData) {
                            if (mTabGroupSyncService == null) return;
                            updateOrClearSharedState(groupData, mTabGroupSyncService);
                        }

                        @Override
                        public void onGroupRemoved(String collaborationId) {
                            if (mTabGroupSyncService == null) return;
                            StripLayoutGroupTitle groupTitle =
                                    StripLayoutUtils.findGroupTitleByCollaborationId(
                                            mStripGroupTitles,
                                            collaborationId,
                                            mTabGroupSyncService);
                            if (groupTitle == null) return;
                            clearSharedTabGroup(groupTitle);
                        }
                    };
            mDataSharingService.addObserver(mDataSharingObserver);
        }

        // Prepare to show tab strip IPH for tab group sync and share notification bubble. Skip
        // initialization if testing value has been set.
        if (mTabStripIphController == null && !mIncognito && mModel.getProfile() != null) {
            Profile modelProfile = mModel.getProfile();
            UserEducationHelper userEducationHelper =
                    new UserEducationHelper(
                            assumeNonNull(mWindowAndroid.getActivity().get()),
                            modelProfile,
                            new Handler(Looper.getMainLooper()));
            Tracker tracker = TrackerFactory.getTrackerForProfile(modelProfile);
            mTabStripIphController =
                    new TabStripIphController(
                            mContext.getResources(), userEducationHelper, tracker);
        }

        updateTitleCacheForInit();
        rebuildStripViews();
    }

    /** Called to notify that the tab state has been initialized. */
    protected void onTabStateInitialized() {
        mTabStateInitialized = true;
        assumeNonNull(mModel);

        if (mPlaceholderStripReady) {
            int numLeftoverPlaceholders = 0;
            for (int i = 0; i < mStripTabs.length; i++) {
                StripLayoutTab stripTab = mStripTabs[i];
                if (stripTab.getIsPlaceholder()) numLeftoverPlaceholders++;
                Tab tab = mModel.getTabById(stripTab.getTabId());
                if (tab != null) {
                    stripTab.setIsPinned(tab.getIsPinned());
                    syncSplitTabPosition(stripTab, tab);
                }
            }
            mPinnedTabsBoundarySupplier.set(getPinnedTabsBoundary());

            RecordHistogram.recordCount1000Histogram(
                    PLACEHOLDER_LEFTOVER_TABS_HISTOGRAM_NAME, numLeftoverPlaceholders);
            RecordHistogram.recordCount1000Histogram(
                    PLACEHOLDER_TABS_CREATED_DURING_RESTORE_HISTOGRAM_NAME,
                    mTabsCreatedDuringRestore);
            RecordHistogram.recordCount1000Histogram(
                    PLACEHOLDER_TABS_NEEDED_DURING_RESTORE_HISTOGRAM_NAME,
                    mPlaceholdersNeededDuringRestore);
            RecordHistogram.deprecatedRecordMediumTimesHistogram(
                    PLACEHOLDER_VISIBLE_DURATION_HISTOGRAM_NAME,
                    SystemClock.uptimeMillis() - mPlaceholderCreationTime);
        }

        // Recreate the StripLayoutTabs from the TabModel, now that all of the real Tabs have been
        // restored. This will reuse valid tabs, discard invalid tabs, and correct tab orders.
        rebuildStripTabs(/* deferAnimations= */ false);
        registerTabsWithUnderlineManager();
        if (getActiveTabId() != Tab.INVALID_TAB_ID) {
            tabSelected(LayoutManagerImpl.time(), getActiveTabId(), Tab.INVALID_TAB_ID);
        }
    }

    private void registerTabsWithUnderlineManager() {
        if (mTabUnderlineManager == null || mModel == null) return;
        for (int i = 0; i < mModel.getCount(); i++) {
            Tab tab = mModel.getTabAt(i);
            if (tab != null) {
                mTabUnderlineManager.registerTab(tab);
            }
        }
    }

    @EnsuresNonNullIf("mTabGroupSyncService")
    private boolean shouldEnableGroupSharing() {
        if (mModel == null) return false;
        Profile profile = mModel.getProfile();
        if (profile == null || profile.isOffTheRecord() || mTabGroupSyncService == null) {
            return false;
        }
        CollaborationService collaborationService =
                CollaborationServiceFactory.getForProfile(profile);
        return collaborationService.getServiceStatus().isAllowedToJoin();
    }

    TabGroupObserver getTabGroupObserverForTesting() {
        return mTabGroupObserver;
    }

    /**
     * Sets the {@link LayerTitleCache} for the tab strip bitmaps.
     *
     * @param layerTitleCache The {@link LayerTitleCache}.
     */
    public void setLayerTitleCache(LayerTitleCache layerTitleCache) {
        mLayerTitleCache = layerTitleCache;
        updateTitleCacheForInit();
        mRenderHost.requestRender();
    }

    public @Nullable LayerTitleCache getLayerTitleCacheForTesting() {
        return mLayerTitleCache;
    }

    private void updateTitleCacheForInit() {
        if (mModel == null || mLayerTitleCache == null) return;

        for (int i = 0; i < mStripGroupTitles.length; ++i) {
            final StripLayoutGroupTitle groupTitle = mStripGroupTitles[i];
            updateGroupTextAndSharedStateUnchecked(groupTitle, /* resizeStrip= */ true);
        }
        for (int i = 0; i < mStripTabs.length; ++i) {
            final StripLayoutTab stripTab = mStripTabs[i];
            if (stripTab.getNotificationBubbleShown()) {
                mLayerTitleCache.updateTabBubble(stripTab.getTabId(), /* showBubble= */ true);
            }
        }
    }

    /** Dismiss iph on the tab strip. */
    private void dismissTabStripSyncIph() {
        if (mTabStripIphController != null) {
            mTabStripIphController.dismissTextBubble();
        }
    }

    /**
     * Helper-specific updates. Cascades the values updated by the animations and flings.
     *
     * @param time The current time of the app in ms.
     * @return Whether or not animations are done.
     */
    public boolean updateLayout(long time) {
        // 1.a. Handle any Scroller movements (flings).
        if (mScrollDelegate.updateScrollInProgress(time)) {
            // 1.b. Scroll still in progress, so request update.
            mUpdateHost.requestUpdate();
        }

        // 2. Handle reordering automatically scrolling the tab strip.
        handleReorderAutoScrolling(time);

        // 3. Update tab spinners.
        updateSpinners(time);

        queueCloseAnimationsIfAny();
        startQueuedAnimationsIfAny();
        updateStrip();

        // If this is the first layout pass, scroll to the active tab so that it is visible.
        // This is needed if the ScrollingStripStacker is being used because the active tab is
        // not guaranteed to be visible.
        if (mIsFirstLayoutPass) {
            bringActiveTabToVisibleArea(time, /* animate= */ false);
            mIsFirstLayoutPass = false;
        }

        // Show IPH on the last synced tab group, so place it at the front of the queue.
        if (mLastSyncedGroupIdForIph != null
                && (mTabStripIphController != null
                        && mTabStripIphController.wouldTriggerIph(IphType.TAB_GROUP_SYNC))) {
            final StripLayoutGroupTitle groupTitle = findGroupTitle(mLastSyncedGroupIdForIph);
            mQueuedIphList.add(
                    0,
                    () ->
                            attemptToShowTabStripIph(
                                    groupTitle,
                                    /* tab= */ null,
                                    IphType.TAB_GROUP_SYNC,
                                    /* enableSnoozeMode= */ false));
            mLastSyncedGroupIdForIph = null;
        }

        // 4. Attempt to show one iph text bubble at a time on tab strip.
        final boolean doneAnimating = mRunningAnimator == null || !mRunningAnimator.isRunning();
        if (doneAnimating && mScrollDelegate.isFinished()) {
            Iterator<QueuedIph> iterator = mQueuedIphList.iterator();
            while (iterator.hasNext()) {
                QueuedIph iphCallback = iterator.next();
                // Remove iph callback from list when the run is successful.
                if (iphCallback.attemptToShow()) {
                    iterator.remove();
                    break;
                }
            }
        }
        return doneAnimating;
    }

    private void recordPinnedOnlyTabStripUserAction() {
        if (!mIsPinnedOnlyStripRecorded && doPinnedTabsOccupyEntireVisibleArea()) {
            mIsPinnedOnlyStripRecorded = true;
            RecordUserAction.record("MobileToolbarPinnedOnlyTabStripSkipInit");
        }
    }

    /**
     * Attempt to show IPH for a group title or a tab.
     *
     * @param groupTitle The group title or its related tab where the IPH should be shown.
     * @param tab The tab to show the IPH on. Pass in {@code null} if the IPH is not tied to a
     *     particular tab.
     * @param iphType The type of the IPH to be shown.
     * @param enableSnoozeMode Whether to enable snooze mode on the IPH.
     * @return true if {@code showIphOnTabStrip} should be executed immediately; false to retry at a
     *     later time.
     */
    // TODO:(crbug.com/375271955) Ensure sync IPH doesn't show when joining a collaboration group.
    private boolean attemptToShowTabStripIph(
            @Nullable StripLayoutGroupTitle groupTitle,
            @Nullable StripLayoutTab tab,
            @IphType int iphType,
            boolean enableSnoozeMode) {
        if (mModel == null || mTabStripIphController == null) return false;

        // If the target view is no longer in the layout (e.g. tab closed or group dissolved),
        // discard the queued callback.
        if ((tab != null && findTabById(tab.getTabId()) != tab)
                || (groupTitle != null
                        && findGroupTitle(groupTitle.getTabGroupId()) != groupTitle)) {
            return true;
        }

        // Remove the showTabStrip callback from the queue, as showing IPH is not applicable in
        // these cases.
        if (mModel.isIncognito()
                || mModel.getProfile() == null
                || (tab == null && groupTitle == null)
                || !mTabStripIphController.wouldTriggerIph(iphType)) {
            return true;
        }
        // Return early if the tab strip is not visible on screen.
        if (Boolean.FALSE.equals(mTabStripVisibleSupplier.get())) {
            return false;
        }

        // Display iph only when the target view is fully visible.
        StripLayoutView view = assumeNonNull(tab == null ? (StripLayoutView) groupTitle : tab);
        if (!view.isVisible() || !isViewCompletelyVisible(view)) {
            return false;
        }

        mTabStripIphController.showIphOnTabStrip(
                groupTitle, tab, mControlContainer, iphType, mHeight, enableSnoozeMode);
        return true;
    }

    private boolean attemptToShowGlicIph() {
        if (mModel == null || mTabStripIphController == null) return false;
        // Remove the showGlicIph callback from the queue, as showing IPH is not applicable in
        // these cases.
        Tab activeTab = mModel.getTabAt(mModel.index());
        if (!GlicUtils.isTabEligibleForGlicIph(activeTab)
                || !mTabStripIphController.wouldTriggerIph(IphType.GLIC_PROMO)
                || mTrailingButtonDelegate.isGlicUiVisible()) {
            return true;
        }
        // Return early if the tab strip is not visible on screen.
        if (Boolean.FALSE.equals(mTabStripVisibleSupplier.get())) {
            return false;
        }
        // Checked after tab strip visibility since a hidden strip makes Glic button visibility
        // return false, which would incorrectly discard the IPH instead of postponing it.
        TintedCompositorButton glicButton = mTrailingButtonDelegate.getGlicButton();
        if (glicButton == null || !mTrailingButtonDelegate.isGlicButtonVisible()) {
            return true;
        }

        // Display IPH pointing to the Glic button.
        mTabStripIphController.showIphOnCompositorButton(
                glicButton, mControlContainer, IphType.GLIC_PROMO, /* enableSnoozeMode= */ false);
        return true;
    }

    /**
     * Attempts to queue Glic IPH for a given tab if it is eligible.
     *
     * @param tab The current tab to check.
     */
    public void attemptToQueueGlicIph(@Nullable Tab tab) {
        if (mTabStripIphController != null
                && mTabStripIphController.wouldTriggerIph(IphType.GLIC_PROMO)
                && GlicUtils.isTabEligibleForGlicIph(tab)) {
            mQueuedIphList.add(() -> attemptToShowGlicIph());
        }
    }

    /** Attempts to queue the Vertical Tabs promo IPH if eligible. */
    public void attemptToQueueVerticalTabsPromoIph(@Nullable Tab tab) {
        if (mModel != null
                && mTabStripIphController != null
                && VerticalTabUtils.isVerticalTabsEligible(mContext)
                && mTabStripIphController.wouldTriggerIph(IphType.VERTICAL_TABS_PROMO)) {
            if (tab == null) {
                return;
            }
            final StripLayoutTab stripTab = findTabById(tab.getId());
            if (stripTab != null) {
                mQueuedIphList.add(
                        () ->
                                attemptToShowTabStripIph(
                                        /* groupTitle= */ null,
                                        stripTab,
                                        IphType.VERTICAL_TABS_PROMO,
                                        /* enableSnoozeMode= */ false));
            }
        }
    }

    /** Returns whether Glic IPH is currently showing on the tab strip. */
    public boolean isGlicIphShowing() {
        return mTabStripIphController != null && mTabStripIphController.isGlicIphShowing();
    }

    void setLastSyncedGroupIdForTesting(@Nullable TabGroupId tabGroupId) {
        mLastSyncedGroupIdForIph = tabGroupId;
    }

    void setTabStripIphControllerForTesting(TabStripIphController tabStripIphController) {
        mTabStripIphController = tabStripIphController;
    }

    void setIsFirstLayoutPassForTesting(boolean isFirstLayoutPass) {
        mIsFirstLayoutPass = isFirstLayoutPass;
    }

    /**
     * Called when a new tab model is selected.
     *
     * @param selected If the new tab model selected is the model that this strip helper associated
     *     with.
     */
    public void tabModelSelected(boolean selected) {
        mSelected = selected;
        if (selected) {
            bringActiveTabToVisibleArea(/* time= */ 0, /* animate= */ false);
        } else {
            clearLastHoveredView();
            finishAnimations();
            // Further drag events go to the newly selected helper, so hide the indicator here.
            hideLinkDropIndicator();
        }
    }

    /** Marks the helper as selected. */
    public void setSelected(boolean selected) {
        mSelected = selected;
    }

    /** Updates the current active tab. */
    private void updateActivatedTab(int newFocusedTabId, int previouslyFocusedTabId) {
        StripLayoutTab previouslyFocusedTab = findTabById(previouslyFocusedTabId);
        StripLayoutTab newFocusedTab = findTabById(newFocusedTabId);
        if (previouslyFocusedTab != null
                && newFocusedTab != null
                && previouslyFocusedTab != newFocusedTab
                && StripLayoutUtils.areTabsInSameSplit(previouslyFocusedTab, newFocusedTab)) {
            // Both foreground halves are already activated.
            return;
        }
        setIsTabActivated(previouslyFocusedTab, /* isActivated= */ false);
        setIsTabActivated(newFocusedTab, /* isActivated= */ true);
    }

    private void setIsTabActivated(@Nullable StripLayoutTab tab, boolean isActivated) {
        if (tab == null) return;
        mTabDelegate.setIsTabActivated(tab, isActivated);
        StripLayoutTab partner = StripLayoutUtils.findSplitPartner(mStripTabs, tab);
        if (partner != null) {
            mTabDelegate.setIsTabActivated(partner, isActivated);
        }
    }

    private void setIsTabHovered(StripLayoutTab tab, boolean isHovered) {
        mTabDelegate.setIsTabHovered(tab, isHovered);
        StripLayoutTab partner = StripLayoutUtils.findSplitPartner(mStripTabs, tab);
        if (partner != null) {
            mTabDelegate.setIsTabHovered(partner, isHovered);
        }
    }

    private void onSplitTabStateChanged(List<Tab> tabs) {
        if (mModel == null || !mTabStateInitialized) return;
        syncSplitTabVisualState(tabs);
        for (Tab tab : tabs) {
            StripLayoutTab stripTab = findTabById(tab.getId());
            if (stripTab != null && (stripTab.willClose() || stripTab.isDying())) {
                // Closing a split pane triggers unsplit before #multipleTabsClosed; let the
                // imminent close animation shrink the closing pane and expand the partner together.
                mUpdateHost.requestUpdate();
                return;
            }
        }
        stopReorderMode(/* isDragCancelled= */ false);
        finishAnimations();
        rebuildStripTabs(/* deferAnimations= */ false);
    }

    private void syncSplitTabVisualState(List<Tab> tabs) {
        int activeTabId = getActiveTabId();
        Tab activeTab = getTabById(activeTabId);
        SplitTabId activeSplitId = activeTab != null ? activeTab.getSplitTabId() : null;
        Tab hoveredTab = mLastHoveredTab != null ? getTabById(mLastHoveredTab.getTabId()) : null;
        SplitTabId hoveredSplitId = hoveredTab != null ? hoveredTab.getSplitTabId() : null;

        for (Tab tab : tabs) {
            StripLayoutTab stripTab = findTabById(tab.getId());
            if (stripTab == null) continue;
            syncSplitTabPosition(stripTab, tab);
            SplitTabId splitId = stripTab.getSplitTabId();

            boolean shouldBeActivated =
                    stripTab.getTabId() == activeTabId
                            || (activeSplitId != null && activeSplitId.equals(splitId));
            if (stripTab.getIsActivated() != shouldBeActivated) {
                mTabDelegate.setIsTabActivated(stripTab, shouldBeActivated);
            }

            boolean shouldBeHovered =
                    stripTab == mLastHoveredTab
                            || (hoveredSplitId != null && hoveredSplitId.equals(splitId));
            if (stripTab.getIsHovered() != shouldBeHovered) {
                mTabDelegate.setIsTabHovered(stripTab, shouldBeHovered);
            }
        }
    }

    private void syncSplitTabPosition(StripLayoutTab stripTab, Tab tab) {
        SplitTabId splitId = tab.getSplitTabId();
        stripTab.setSplitTabId(splitId);
        if (splitId != null) {
            @StripLayoutTab.SplitViewPosition
            int splitViewPosition =
                    switch (StripLayoutUtils.getIndexOfTabInSplit(assumeNonNull(mModel), tab)) {
                        case 0 -> StripLayoutTab.SplitViewPosition.START;
                        case 1 -> StripLayoutTab.SplitViewPosition.END;
                        default -> StripLayoutTab.SplitViewPosition.NONE;
                    };
            stripTab.setSplitViewPosition(splitViewPosition);
        }
    }

    /**
     * Called when a tab get selected.
     *
     * @param time The current time of the app in ms.
     * @param id The id of the newly active tab.
     * @param prevId The id of the previously active tab.
     */
    public void tabSelected(long time, int id, int prevId) {
        StripLayoutTab stripTab = findTabById(id);
        // TODO(crbug.com/469826110): Switch to an assert when we can no longer get a #tabSelected
        //  event before the tab is recreated (e.g. through an undone closure).
        if (stripTab == null) return;

        updateActivatedTab(id, prevId);
        updateCloseButtons();

        if (!mReorderDelegate.getInReorderMode()) {
            // If the tab was selected through a method other than the user tapping on the strip, it
            // may not be currently visible. Scroll if necessary.
            bringActiveTabToVisibleArea(time, /* animate= */ true);
        }

        mUpdateHost.requestUpdate();

        Tab tab = getTabById(id);
        updateSelectionAccessibilityDescription(stripTab, tab);
        if (prevId != Tab.INVALID_TAB_ID) {
            updateSelectionAccessibilityDescription(findTabById(prevId), getTabById(prevId));
        }

        attemptToQueueGlicIph(tab);
        attemptToQueueVerticalTabsPromoIph(tab);
    }

    private void updateSelectionAccessibilityDescription(
            @Nullable StripLayoutTab stripTab, @Nullable Tab tab) {
        setAccessibilityDescription(stripTab, tab);
        if (stripTab != null) {
            StripLayoutTab partner = StripLayoutUtils.findSplitPartner(mStripTabs, stripTab);
            if (partner != null) {
                setAccessibilityDescription(partner, getTabById(partner.getTabId()));
            }
        }
    }

    /**
     * Called when a tab has been moved in the tabModel.
     *
     * @param id The id of the Tab.
     * @param oldIndex The old index of the tab in the {@link TabModel}.
     * @param newIndex The new index of the tab in the {@link TabModel}.
     */
    public void tabMoved(int id, int oldIndex, int newIndex) {
        // See crbug.com/455498650. When re-parenting a tab group, the sequence of events is such
        // that we move a tab (out of the group), then attempt to close it. The delayed close
        // animations need to be completed between each event to avoid interacting with stale state.
        if (hasPendingOrRunningCloseAnimations()) finishAnimations();
        StripLayoutTab tab = findTabById(id);
        if (tab == null || oldIndex == newIndex) return;

        // 1. If the tab is already at the right spot, don't do anything.
        int index = findIndexForTab(id);
        if (index == newIndex) return;

        // 2. Swap the tabs.
        StripLayoutUtils.moveElement(mStripTabs, index, newIndex);
        if (!mMovingGroup) rebuildStripViewsAfterMove();
    }

    /**
     * Called when a tab will be closed. When called, the closing tab will be part of the model.
     *
     * @param tab The tab that will be closed.
     */
    public void willCloseTab(Tab tab) {
        if (tab == null) return;
        updateGroupTextAndSharedState(tab.getTabGroupId());
        onWillCloseView(findTabById(tab.getId()));
    }

    /**
     * Called when a tab is being closed. When called, the closing tab will not be part of the
     * model.
     *
     * @param tab The {@link Tab} being closed.
     */
    public void tabClosed(Tab tab) {
        if (findTabById(tab.getId()) == null) return;
        multipleTabsClosed(Collections.singletonList(tab));
    }

    /**
     * Called when multiple tabs are being closed. When called, the closing tabs will not be part of
     * the model.
     *
     * @param tabs The list of tabs that are being closed.
     */
    public void multipleTabsClosed(List<Tab> tabs) {
        for (Tab tab : tabs) {
            StripLayoutTab stripTab = findTabById(tab.getId());
            if (stripTab != null && !stripTab.isDying()) {
                mClosingTabs.add(stripTab);
            }
            if (mTabUnderlineManager != null) {
                mTabUnderlineManager.unregisterTab(tab.getId());
            }
        }
        if (!mClosingTabs.isEmpty()) {
            requestCloseAnimations();
        } else {
            // TODO(crbug.com/443337907): Can be removed once we update the tab strip close buttons
            //  to this new animation method.
            rebuildStripTabs(/* deferAnimations= */ false);
            clearPendingMouseTabClosureState();
        }
    }

    /** Called when all tabs are closed at once. */
    public void willCloseAllTabs() {
        rebuildStripTabs(/* deferAnimations= */ false);
    }

    /**
     * Called when a set of tabs are going to be closed.
     *
     * @param tabs The list of tabs being closed.
     * @param isAllTabs Whether all tabs are closing.
     * @param allowUndo Whether undo is allowed for this closure.
     */
    public void willCloseTabs(List<Tab> tabs, boolean isAllTabs, boolean allowUndo) {
        if (isAllTabs) {
            willCloseAllTabs();
            return;
        }
        for (Tab tab : tabs) {
            willCloseTab(tab);
        }
    }

    /**
     * Called when a tab close has been undone and the tab has been restored. This also re-selects
     * the last tab the user was on before the tab was closed.
     *
     * @param time The current time of the app in ms.
     * @param id The id of the Tab.
     */
    public void tabClosureCancelled(long time, int id) {
        if (mModel == null) return;
        finishAnimations();
        final boolean selected = TabModelUtils.getCurrentTabId(mModel) == id;
        tabCreated(time, id, selected, true, false);
        updateGroupTextAndSharedState(mModel.getTabByIdChecked(id).getTabGroupId());
    }

    /**
     * Called when a tab is created from the top left button.
     *
     * @param time The current time of the app in ms.
     * @param id The id of the newly created tab.
     * @param selected Whether the tab will be selected.
     * @param closureCancelled Whether the tab was restored by a tab closure cancellation.
     * @param onStartup Whether the tab is being unfrozen during startup.
     */
    public void tabCreated(
            long time, int id, boolean selected, boolean closureCancelled, boolean onStartup) {
        if (findTabById(id) != null) return;

        // 1. If tab state is still initializing, replace the matching placeholder tab.
        if (!mTabStateInitialized) {
            replaceNextPlaceholder(id, selected, onStartup);

            return;
        }

        // Otherwise, 2. Build any tabs that are missing. Determine if it will be collapsed.
        finishAnimationsAndPushTabUpdates();
        List<Animator> animationList = rebuildStripTabs(!onStartup);
        Tab tab = getTabById(id);
        boolean collapsed = false;
        if (tab != null) {
            if (mTabUnderlineManager != null) {
                mTabUnderlineManager.registerTab(tab);
            }
            TabGroupId tabGroupId = tab.getTabGroupId();
            updateGroupTextAndSharedState(tabGroupId);
            if (tabGroupId != null && mModel != null && mModel.getTabGroupCollapsed(tabGroupId)) {
                if (selected) {
                    mModel.setTabGroupCollapsed(tabGroupId, /* isCollapsed= */ false);
                } else {
                    collapsed = true;
                }
            }
        }

        // 3. Start an animation for the newly created tab, unless it is collapsed.
        if (animationList == null) animationList = new ArrayList<>();
        StripLayoutTab stripTab = findTabById(id);
        if (stripTab != null) {
            updateTabCollapsed(stripTab, collapsed, false);
            if (!onStartup && !collapsed) startAnimations(animationList);
        }

        // 4. If the new tab will be selected, scroll it to view. If the new tab will not be
        // selected, scroll the currently active tab to view. Skip auto-scrolling if the tab is
        // being created due to a tab closure being undone.
        if (stripTab != null && !closureCancelled && !collapsed) {
            updateScrollOffsetLimits();
            computeIdealViewPositions();
            boolean animate = !onStartup;
            if (selected) {
                float delta = calculateDeltaToMakeViewVisible(stripTab);
                setScrollForScrollingTabStacker(
                        delta, /* isDeltaHorizontal= */ true, animate, time);
            } else {
                bringActiveTabToVisibleArea(time, animate);
            }
        }

        // 5. Trigger IPH for tab tearing on XR if applicable.
        if (DeviceInfo.isXr()
                && mStripTabs.length > 1
                && !onStartup
                && !closureCancelled
                && stripTab != null) {
            mQueuedIphList.add(
                    () ->
                            attemptToShowTabStripIph(
                                    /* groupTitle= */ null,
                                    stripTab,
                                    IphType.TAB_TEARING_XR,
                                    /* enableSnoozeMode= */ true));
        }

        // 6. Notify the new tab was selected. This may be needed if we get a tab's selected event
        // before its creation event, such as when a tab is reselected for an undone closure.
        // See crbug.com/469826110.
        if (selected) {
            tabSelected(time, id, findActivatedStripTabId());
        }

        mUpdateHost.requestUpdate();
    }

    private void runTabAddedAnimator(List<Animator> animationList, StripLayoutTab tab) {
        animationList.add(
                CompositorAnimator.ofFloatProperty(
                        mUpdateHost.getAnimationHandler(),
                        tab,
                        StripLayoutTab.Y_OFFSET,
                        tab.getHeight(),
                        0f,
                        ANIM_TAB_CREATED_MS));
        startAnimations(animationList);
    }

    /**
     * Set the relevant tab model metadata prior to the tab state initialization.
     *
     * @param activeTabIndexOnStartup What the active tab index should be after tabs finish
     *     restoring.
     * @param tabCountOnStartup What the tab count should be after tabs finish restoring.
     * @param createdTabOnStartup If an additional tab was created on startup (e.g. through intent).
     */
    protected void setTabModelStartupInfo(
            int tabCountOnStartup, int activeTabIndexOnStartup, boolean createdTabOnStartup) {
        mTabCountOnStartup = tabCountOnStartup;
        mActiveTabIndexOnStartup = activeTabIndexOnStartup;
        mCreatedTabOnStartup = createdTabOnStartup;

        // Avoid creating the placeholder strip if we have an invalid active tab index.
        if (mActiveTabIndexOnStartup < 0 || mActiveTabIndexOnStartup >= mTabCountOnStartup) return;

        // If tabs are still being restored on startup, create placeholder tabs to mitigate jank.
        if (!mTabStateInitialized) {
            prepareEmptyPlaceholderStripLayout();

            // If the TabModel has already been set, then replace placeholders for restored tabs.
            if (mModel != null) replacePlaceholdersForRestoredTabs();
        }
    }

    /**
     * Creates the placeholder tabs that will be shown on startup before the tab state is
     * initialized.
     */
    private void prepareEmptyPlaceholderStripLayout() {
        // TODO(crbug.com/41497111): Investigate if we can update for tab group indicators.
        if (mPlaceholderStripReady || mTabStateInitialized) return;

        // 1. Fill with placeholder tabs.
        mStripTabs = new StripLayoutTab[mTabCountOnStartup];
        for (int i = 0; i < mStripTabs.length; i++) {
            mStripTabs[i] = createPlaceholderStripTab();
        }
        rebuildStripViews();

        // 2. Initialize the draw parameters.
        finishAnimationsAndCloseDyingTabs();
        computeAndUpdateTabWidth(false, false);

        // 3. Scroll the strip to bring the active tab to view and ensure that the active tab
        // container is visible.
        if (mActiveTabIndexOnStartup != TabModel.INVALID_TAB_INDEX) {
            bringActiveTabToVisibleArea(LayoutManagerImpl.time(), /* animate= */ false);
            StripLayoutTabDelegate.setTabVisibility(
                    mStripTabs[mActiveTabIndexOnStartup], /* isVisible= */ true);
        }

        // 4. Mark that the placeholder strip layout is ready and request a visual update.
        mPlaceholderStripReady = true;
        mPlaceholderCreationTime = SystemClock.uptimeMillis();
        mUpdateHost.requestUpdate();
    }

    /**
     * Replace placeholders for all tabs that have already been restored. Do so by updating all
     * relevant properties in the StripLayoutTab (id).
     */
    private void replacePlaceholdersForRestoredTabs() {
        if (!mPlaceholderStripReady || mTabStateInitialized || mModel == null) return;

        // If the number of tabs is less than the expected active tab index, it means that there
        // will need to be placeholders before the active tab. If this is the case, replace the
        // active tab later to ensure it's at the correct index.
        int numTabsToCopy = mModel.getCount();
        if (mCreatedTabOnStartup) numTabsToCopy--;
        boolean needPlaceholdersBeforeActiveTab =
                numTabsToCopy <= mActiveTabIndexOnStartup && mSelectedOnStartup;
        if (needPlaceholdersBeforeActiveTab && numTabsToCopy > 0) numTabsToCopy--;
        mCurrentPlaceholderIndex = numTabsToCopy;

        // There should not be more restored tabs than the allotted placeholder tabs.
        assert numTabsToCopy <= mStripTabs.length;

        // 1. Replace the placeholder tabs by updating the relevant properties.
        for (int i = 0; i < numTabsToCopy; i++) {
            final StripLayoutTab stripTab = mStripTabs[i];
            final Tab tab = mModel.getTabAt(i);

            pushPropertiesToPlaceholder(stripTab, tab);
        }
        if (!needPlaceholdersBeforeActiveTab) mActiveTabReplaced = true;

        // 2. If a new tab was created on startup (e.g. through intent), copy it over now.
        if (mCreatedTabOnStartup) {
            final StripLayoutTab stripTab = mStripTabs[mStripTabs.length - 1];
            final Tab tab = mModel.getTabAt(mModel.getCount() - 1);

            pushPropertiesToPlaceholder(stripTab, tab);
        }

        // 3. If the active tab could not be copied earlier, copy it over now at the correct index.
        if (needPlaceholdersBeforeActiveTab) {
            int prevActiveIndex = mModel.getCount() - 1;
            if (mCreatedTabOnStartup) prevActiveIndex--;

            if (prevActiveIndex >= 0) {
                final StripLayoutTab stripTab = mStripTabs[mActiveTabIndexOnStartup];
                final Tab tab = mModel.getTabAt(prevActiveIndex);

                pushPropertiesToPlaceholder(stripTab, tab);

                mActiveTabReplaced = true;
            }
        }

        // 4. Request new frame.
        mRenderHost.requestRender();
    }

    private void replaceNextPlaceholder(int id, boolean isActivated, boolean onStartup) {
        assert !mTabStateInitialized;

        // Placeholders are not yet ready. This strip tab will instead be created when we
        // prepare the placeholder strip.
        if (!mPlaceholderStripReady) return;

        // The active tab is handled separately.
        if (mCurrentPlaceholderIndex == mActiveTabIndexOnStartup && mSelectedOnStartup) {
            mCurrentPlaceholderIndex++;
        }

        // Tab manually created while tabs were still restoring on startup.
        if (!onStartup) {
            mTabsCreatedDuringRestore++;
            return;
        }

        // Unexpectedly ran out of placeholders.
        if (mCurrentPlaceholderIndex >= mStripTabs.length && !isActivated) {
            mPlaceholdersNeededDuringRestore++;
            return;
        }

        // Replace the matching placeholder.
        int replaceIndex;
        if (isActivated || !mActiveTabReplaced) {
            replaceIndex = mActiveTabIndexOnStartup;
            mActiveTabReplaced = true;
        } else {
            // Should match the index in the model. Though there are some mechanisms to return us to
            // a "valid" state that may break this, such as ensuring that grouped tabs are
            // contiguous. See https://crbug.com/329191924 for details.
            replaceIndex = mCurrentPlaceholderIndex++;
            if (mModel == null || replaceIndex != mModel.indexOf(getTabById(id))) return;
        }

        if (replaceIndex >= 0 && replaceIndex < mStripTabs.length) {
            final StripLayoutTab placeholderTab = mStripTabs[replaceIndex];
            final Tab tab = getTabById(id);

            pushPropertiesToPlaceholder(placeholderTab, tab);

            if (placeholderTab.isVisible()) {
                mRenderHost.requestRender();
            }
        }
    }

    /** Returns The expected tab count after tabs finish restoring. */
    protected int getTabCountOnStartupForTesting() {
        return mTabCountOnStartup;
    }

    /** Returns The expected active tab index after tabs finish restoring. */
    protected int getActiveTabIndexOnStartupForTesting() {
        return mActiveTabIndexOnStartup;
    }

    /** Returns Whether a non-restored tab was created during startup (e.g. through intent). */
    protected boolean getCreatedTabOnStartupForTesting() {
        return mCreatedTabOnStartup;
    }

    /**
     * Called to hide close tab buttons when tab width is <156dp when min tab width is 108dp or for
     * partially visible tabs at the edge of the tab strip when min tab width is set to >=156dp.
     */
    private void updateCloseButtons() {
        boolean anyVisibilityChange = false;

        final int count = mStripTabs.length;
        float visibleLeftBound = getLeftPaddingToDraw();
        float visibleRightBound = mWidth - getRightPaddingToDraw();

        for (int i = 0; i < count; i++) {
            final StripLayoutTab tab = mStripTabs[i];
            boolean isLastTab = i == mStripTabs.length - 1;
            anyVisibilityChange |=
                    mTabDelegate.updateTabCloseButtonVisibility(
                            tab,
                            isLastTab,
                            mLeftFadeWidth,
                            mRightFadeWidth,
                            visibleLeftBound,
                            visibleRightBound,
                            mNewTabButton,
                            mIsFirstLayoutPass);
        }
        if (anyVisibilityChange) {
            // If close buttons appear / disappear, the CompositorView's keyboard focus index will
            // be wrong; fix it.
            // Note that we guard this in an if(anyVisibilityChange) block to avoid requesting
            // updates unnecessarily (which would hurt performance).
            mUpdateHost.requestUpdate(
                    () -> {
                        @Nullable StripLayoutView keyboardFocusedView = getKeyboardFocusedView();
                        if (keyboardFocusedView != null) {
                            mManagerHost.requestKeyboardFocus(mSceneOverlay, keyboardFocusedView);
                        }
                    });
        }
    }

    private void updateTabContainersAndDividers() {
        StripLayoutView[] viewsOnStrip = StripLayoutUtils.getViewsOnStrip(mStripViews);
        for (int i = 0; i < viewsOnStrip.length; ++i) {
            if (!(viewsOnStrip[i] instanceof StripLayoutTab currTab)) continue;

            // 1. Set container visibility. Handled in a separate animation for hovered tabs.
            if (!currTab.getIsHovered()) {
                StripLayoutTabDelegate.updateTabVisibility(currTab);
            }
            boolean currContainerHidden = StripLayoutTabDelegate.isTabHidden(currTab);

            // 2. Set start divider visibility.
            if (i > 0 && viewsOnStrip[i - 1] instanceof StripLayoutTab prevTab) {
                boolean prevContainerHidden = StripLayoutTabDelegate.isTabHidden(prevTab);
                boolean prevTabHasMargin = prevTab.getTrailingMargin() > 0;
                boolean sameSplit = StripLayoutUtils.areTabsInSameSplit(prevTab, currTab);
                boolean startDividerVisible =
                        !currTab.isDying()
                                && !sameSplit
                                && currContainerHidden
                                && (prevContainerHidden || prevTabHasMargin);
                currTab.setStartDividerVisible(startDividerVisible);
            } else {
                currTab.setStartDividerVisible(/* visible= */ false);
            }

            // 3. Set end divider visibility. May be forced hidden for group reorder.
            if (currTab.shouldForceHideEndDivider()) {
                currTab.setEndDividerVisible(/* visible= */ false);
            } else {
                boolean isLastTab = i == (viewsOnStrip.length - 1);
                boolean endDividerVisible =
                        (isLastTab || viewsOnStrip[i + 1] instanceof StripLayoutGroupTitle)
                                && currContainerHidden
                                && !currTab.isDying();
                currTab.setEndDividerVisible(endDividerVisible);
            }
        }
    }

    private void updateTouchableRect() {
        // Make the entire strip touchable when during dragging / reordering mode.
        boolean isTabDraggingInProgress = isViewDraggingInProgress();
        if (mReorderDelegate.getInReorderMode() || isTabDraggingInProgress) {
            mTouchableRect.set(getLeftBound(), 0, getRightBound(), mHeight);
            return;
        }

        if (mStripViews.length == 0) {
            mTouchableRect.setEmpty();
            return;
        }

        // Get the bounding box of all strip views (excludes new tab and trailing buttons).
        StripLayoutView firstStripView = mStripViews[0];
        StripLayoutView lastStripView = mStripViews[mStripViews.length - 1];

        float leftBound = firstStripView.getDrawX();
        float rightBound = lastStripView.getDrawX() + lastStripView.getWidth();
        float minLeft = getLeftBound();
        float maxRight = mWidth - mRightMargin;

        if (LocalizationUtils.isLayoutRtl()) {
            leftBound = lastStripView.getDrawX();
            rightBound = firstStripView.getDrawX() + firstStripView.getWidth();
            minLeft = mLeftMargin;
            maxRight = getRightBound();
        }

        // Clamp the bounding box to the visible area (excluding reserved margins for the NTB and
        // trailing buttons).
        float left = Math.max(leftBound, minLeft);
        float right = Math.min(rightBound, maxRight);

        // Ensure left is not greater than right, which can happen if all tabs are off-screen.
        if (left > right) {
            mTouchableRect.setEmpty();
        } else {
            mTouchableRect.set(left, 0, right, mHeight);
        }
    }

    /**
     * Called when a tab has started loading resources.
     *
     * @param id The id of the Tab.
     */
    public void tabLoadStarted(int id) {
        StripLayoutTab tab = findTabById(id);
        if (tab != null) tab.loadingStarted();
    }

    /**
     * Called when a tab has stopped loading resources.
     *
     * @param id The id of the Tab.
     */
    public void tabLoadFinished(int id) {
        StripLayoutTab tab = findTabById(id);
        if (tab != null) tab.loadingFinished();
    }

    /**
     * Called on touch drag event.
     *
     * @param x The x coordinate of the end of the drag event.
     * @param y The y coordinate of the end of the drag event.
     * @param deltaX The number of pixels dragged in the x direction.
     */
    public void drag(float x, float y, float deltaX) {
        deltaX = MathUtils.flipSignIf(deltaX, LocalizationUtils.isLayoutRtl());

        // 1. Reset the button state.
        mNewTabButton.drag(x, y);
        mTabSearchButton.drag(x, y);

        // 2.a. Enter reorder mode either if the view was initially clicked by a mouse OR the view
        // was long-pressed, but we suppressed reorder mode to instead show the view's context menu.
        // In the second case, dismiss the aforementioned context menu.
        if (mDelayedReorderView != null
                && !mReorderDelegate.getInReorderMode()
                && (Math.abs(x - mDelayedReorderInitialX) > INITIATE_REORDER_DRAG_THRESHOLD
                        || !isViewContextMenuShowing())) {
            if (isViewContextMenuShowing()) dismissContextMenu();
            // Intentionally start the reorder at the initial long-press x. The difference from the
            // current event (accumulatedDeltaX in step 3) will then "snap" the interacting view to
            // its expected position.
            startReorderMode(
                    mDelayedReorderInitialX, y, mDelayedReorderView, ReorderType.START_DRAG_DROP);
            resetDelayedReorderState();
        } else if (mReorderDelegate.getInReorderMode()) {
            // 2.b. If already reordering, instead update the in-progress reorder.
            if (hasPendingOrRunningCloseAnimations()) finishAnimations();
            mReorderDelegate.updateReorderPosition(
                    mStripViews,
                    mStripGroupTitles,
                    mStripTabs,
                    x,
                    deltaX,
                    ReorderType.DRAG_WITHIN_STRIP);
        } else if (!isViewContextMenuShowing()) {
            // 2.c. Otherwise, if the context menu is not showing, scroll the tab strip.
            if (!mIsStripScrollInProgress) {
                mIsStripScrollInProgress = true;
                RecordUserAction.record("MobileToolbarSlideTabs");
                onStripScrollStart();
            }
            mScrollDelegate.setScrollOffset(mScrollDelegate.getScrollOffset() + deltaX);
        }

        mUpdateHost.requestUpdate();
    }

    private void onStripScrollStart() {
        long currentTime = SystemClock.elapsedRealtime();

        // If last scroll is within the max allowed interval, do not reset start time.
        if (mMostRecentTabScroll != null
                && currentTime - mMostRecentTabScroll
                        <= TAB_SWITCH_METRICS_MAX_ALLOWED_SCROLL_INTERVAL) {
            mMostRecentTabScroll = currentTime;
            return;
        }

        mTabScrollStartTime = currentTime;
        mMostRecentTabScroll = currentTime;
    }

    /**
     * Called on touch fling event. This is called before the onUpOrCancel event.
     *
     * @param time The current time of the app in ms.
     * @param velocityX The amount of velocity in the x direction.
     */
    public void fling(long time, float velocityX) {
        // 1. If we're currently in reorder mode or the context menu is showing, don't allow the
        // user to fling.
        if (mReorderDelegate.getInReorderMode() || isViewContextMenuShowing()) return;

        // 2. Begin scrolling.
        mScrollDelegate.fling(
                time, MathUtils.flipSignIf(velocityX, LocalizationUtils.isLayoutRtl()));
        mUpdateHost.requestUpdate();
    }

    /**
     * Called on onDown event.
     *
     * @param x The x position of the event.
     * @param y The y position of the event.
     * @param buttons State of all buttons that are pressed.
     */
    public void onDown(float x, float y, int buttons) {
        // When triggering the context menu via long-press, the IPH bubble closes
        // (setDismissOnTouch(true)) on touch. UserEducationHelper waits 200ms and then runs
        // onDismissCallback, which sets isVerticalTabsIphShowing = false, and fails to highlight
        // the menu item. We save mVerticalTabsIphShowing here to avoid this issue.
        mWasVerticalTabsIphShowingOnDown =
                mTabStripIphController != null && mTabStripIphController.isVerticalTabsIphShowing();
        resetTabCloseButtonPressedState();
        if (mNewTabButton.onDown(x, y, buttons) || mTabSearchButton.onDown(x, y, buttons)) {
            mRenderHost.requestRender();
            return;
        }

        StripLayoutView clickedView = getViewAtPositionX(x, /* includeGroupTitles= */ true);
        if (clickedView instanceof StripLayoutTab clickedTab
                && clickedTab.checkCloseHitTest(x, y)) {
            clickedTab.setClosePressed(/* closePressed= */ true, buttons);
            mTabWithCloseButtonPressed = clickedTab;
            mRenderHost.requestRender();
        } else if (MotionEventUtils.isPrimaryButton(buttons)) {
            mDelayedReorderView = clickedView;
            mDelayedReorderInitialX = x;
        }

        if (!mScrollDelegate.isFinished()) mScrollDelegate.stopScroll();
    }

    /**
     * Called on long press touch event.
     *
     * @param x The x coordinate of the position of the press event.
     * @param y The y coordinate of the position of the press event.
     */
    public void onLongPress(float x, float y) {
        resetTabCloseButtonPressedState();
        StripLayoutView stripView = determineClickedView(x, y, /* buttons= */ 0);

        if (stripView == null || stripView == mNewTabButton) {
            // Show the tab strip context menu at the long-press position on the empty space or new
            // tab button.
            showTabStripContextMenu(x, y);
            return;
        }

        // If long-pressed on tab (not on close button) or group, mark for delayed reorder during
        // drag.
        if ((stripView instanceof StripLayoutTab clickedTab && !clickedTab.checkCloseHitTest(x, y))
                || stripView instanceof StripLayoutGroupTitle) {
            mDelayedReorderView = stripView;
            mDelayedReorderInitialX = x;
        }
        stripView.handleLongClick();
    }

    /** Returns {@code true} if a context menu triggered from long-pressing a view is showing. */
    private boolean isViewContextMenuShowing() {
        return (mTabGroupContextMenuCoordinator != null
                        && mTabGroupContextMenuCoordinator.isMenuShowing())
                || (mTabContextMenuCoordinator != null
                        && mTabContextMenuCoordinator.isMenuShowing())
                || (mTabStripContextMenuCoordinator != null
                        && mTabStripContextMenuCoordinator.isMenuShowing())
                || (mTrailingButtonDelegate != null && mTrailingButtonDelegate.isMenuShowing());
    }

    @VisibleForTesting
    void dismissContextMenu() {
        if (mTabGroupContextMenuCoordinator != null) mTabGroupContextMenuCoordinator.dismiss();
        if (mTabContextMenuCoordinator != null) mTabContextMenuCoordinator.dismiss();
        if (mTabStripContextMenuCoordinator != null) mTabStripContextMenuCoordinator.dismiss();
        if (mTrailingButtonDelegate != null) {
            mTrailingButtonDelegate.dismissContextMenu();
        }
    }

    /**
     * Shows the tab group context menu for group with title {@code groupTitle}. {@code
     * shouldWaitForUpdate} should be true when we expect that the tab strip is actually changing,
     * but it should be false otherwise; if it is incorrectly true, the context menu will not be
     * shown until after the tab strip changes in some way.
     *
     * @param groupTitle The title of the group to open.
     * @param shouldWaitForUpdate Whether we expect that the tab strip needs to change before the
     *     tab group context menu can be shown.
     */
    private void showTabGroupContextMenu(
            @Nullable StripLayoutGroupTitle groupTitle, boolean shouldWaitForUpdate) {
        if (mModel == null) return;
        if (mTabGroupContextMenuCoordinator == null) {
            mTabGroupContextMenuCoordinator =
                    TabGroupContextMenuCoordinator.createContextMenuCoordinator(
                            mModel,
                            mMultiInstanceManager,
                            mWindowAndroid,
                            mDataSharingTabManager,
                            (groupId, toLeft) -> {
                                // Don't use anchorTab here, since that will be the anchor of the
                                // first-opened tab context menu (it won't change when a new context
                                // menu is opened).
                                if (hasPendingOrRunningCloseAnimations()) finishAnimations();
                                StripLayoutGroupTitle targetGroupTitle = findGroupTitle(groupId);
                                if (targetGroupTitle == null) return;
                                mReorderDelegate.reorderViewInDirection(
                                        mTabDelegate,
                                        mStripViews,
                                        mStripGroupTitles,
                                        mStripTabs,
                                        targetGroupTitle,
                                        toLeft);
                            },
                            TabClosingSource.TABLET_TAB_STRIP,
                            TabStripLayoutType.HORIZONTAL,
                            /* onMenuDismissedCallback= */ null);
        }
        StripLayoutUtils.performHapticFeedback(mControlContainer);

        if (shouldWaitForUpdate) {
            // We do this after a requestUpdate so that the view will have the correct position for
            // the tab group title.
            // We may need to do something different after adding animations.
            // TODO(crbug.com/354983679): Investigate adding animations.
            mUpdateHost.requestUpdate(() -> showTabGroupContextMenuHelper(groupTitle));
        } else {
            showTabGroupContextMenuHelper(groupTitle);
        }
    }

    /**
     * Shows {@code mTabGroupContextMenuCoordinator} given a group title. This method assumes that
     * {@code mTabGroupContextMenuCoordinator} has been correctly set. See {@link
     * this#showTabGroupContextMenu(StripLayoutGroupTitle, boolean)}.
     *
     * @param groupTitle The title of the group.
     */
    private void showTabGroupContextMenuHelper(@Nullable StripLayoutGroupTitle groupTitle) {
        // No-op if the tab group isn't found in sync (it might have been removed from another
        // device and will be cleaned up here soon).
        if (groupTitle == null || groupTitle.getTabGroupId() == null) return;
        // Popup menu requires screen coordinates for anchor view. Get absolute position for title.
        RectProvider anchorRectProvider = new RectProvider();
        groupTitle.getAnchorRect(anchorRectProvider.getRect());
        getAdjustedAnchorRect(anchorRectProvider);
        // If the menu is already showing (which may happen if the user does two long presses in
        // quick succession and showing the menu is slow), then abort.
        // Also note that we can assume mTabGroupContextMenuCoordinator is non-null since this
        // method should only be called after mTabGroupContextMenuCoordinator is initialized.
        if (assumeNonNull(mTabGroupContextMenuCoordinator).isMenuShowing()) return;
        mTabGroupContextMenuCoordinator.showMenu(anchorRectProvider, groupTitle.getTabGroupId());
    }

    private void showTabContextMenu(List<Integer> tabIds, StripLayoutTab anchorTab) {
        if (mModel == null) return;
        if (mTabContextMenuCoordinator == null) {
            TabGroupCreationCallback tabGroupCreationCallback =
                    (newTabGroupId) ->
                            showTabGroupContextMenu(
                                    findGroupTitle(TabGroupId.fromRawToken(newTabGroupId)),
                                    /* shouldWaitForUpdate= */ true);
            if (mTabGroupListBottomSheetCoordinator == null) {
                mTabGroupListBottomSheetCoordinator =
                        mTabGroupListBottomSheetCoordinatorFactory.create(
                                mContext,
                                assumeNonNull(mModel.getProfile()),
                                tabGroupCreationCallback,
                                /* tabMovedCallback= */ null,
                                mModel,
                                mBottomSheetController,
                                /* supportsShowNewGroup= */ true,
                                /* destroyOnHide= */ false,
                                mWindowAndroid,
                                mDataSharingTabManager.getTabGroupUiActionHandler());
            }
            mTabContextMenuCoordinator =
                    TabContextMenuCoordinator.createContextMenuCoordinator(
                            () -> mModel,
                            mTabGroupListBottomSheetCoordinator,
                            tabGroupCreationCallback,
                            mMultiInstanceManager,
                            mShareDelegateSupplier,
                            mWindowAndroid,
                            assertNonNull(mWindowAndroid.getActivity().get()),
                            mTabBookmarkerSupplier,
                            (ids, toLeft) -> {
                                // Don't use anchorTab here, since that will be the anchor of the
                                // first-opened tab context menu (it won't change when a new context
                                // menu is opened).
                                if (hasPendingOrRunningCloseAnimations()) finishAnimations();
                                StripLayoutTab stripTab = findTabById(ids.getAnchorTabId());
                                if (stripTab == null) return;
                                mReorderDelegate.reorderViewInDirection(
                                        mTabDelegate,
                                        mStripViews,
                                        mStripGroupTitles,
                                        mStripTabs,
                                        stripTab,
                                        toLeft);
                            },
                            mSnackbarManager,
                            mActivityResultTracker,
                            mWindowAndroid.getModalDialogManager(),
                            TabClosingSource.TABLET_TAB_STRIP,
                            mCanActivateTabLayoutToggleMenuSupplier,
                            TabStripLayoutType.HORIZONTAL,
                            mDataSharingTabManager.getTabGroupUiActionHandler(),
                            /* onMenuDismissedCallback= */ null);
        }
        RectProvider anchorRectProvider = new RectProvider();
        anchorTab.getAnchorRect(anchorRectProvider.getRect());
        getAdjustedAnchorRect(anchorRectProvider);
        StripLayoutUtils.performHapticFeedback(mControlContainer);
        // Covers both long-press and right-clicks.
        boolean shouldHighlightShowTabsVertically =
                mWasVerticalTabsIphShowingOnDown
                        || (mTabStripIphController != null
                                && mTabStripIphController.isVerticalTabsIphShowing());
        mWasVerticalTabsIphShowingOnDown = false;
        mTabContextMenuCoordinator.showMenu(
                anchorRectProvider,
                new AnchorInfo(anchorTab.getTabId(), tabIds),
                shouldHighlightShowTabsVertically);
    }

    /**
     * Opens the context menu for the keyboard-focused view, if applicable.
     *
     * @return Whether the context menu was successfully opened.
     */
    public boolean openKeyboardFocusedContextMenu() {
        @Nullable StripLayoutView focusedView = getKeyboardFocusedView();
        if (focusedView == null) return false;
        return showContextMenu(focusedView);
    }

    /**
     * Moves the currently keyboard-selected strip view to the left or right by one position.
     *
     * @param toLeft Whether to move towards the left (note: this is left even in RTL).
     * @return Whether the item was successfully reordered.
     */
    public boolean moveSelectedStripView(boolean toLeft) {
        if (mModel == null || !mTabStateInitialized) return false;
        @Nullable StripLayoutView focusedView = getKeyboardFocusedView();
        if (focusedView == null || focusedView.isDying()) return false;
        if (focusedView instanceof StripLayoutTab stripTab) {
            if (stripTab.getTabId() == Tab.INVALID_TAB_ID) return false;
        } else if (!(focusedView instanceof StripLayoutGroupTitle)) {
            return false;
        }
        if (hasPendingOrRunningCloseAnimations()) {
            finishAnimations();
            focusedView = getKeyboardFocusedView();
            if (focusedView == null) return false;
        }
        mReorderDelegate.reorderViewInDirection(
                mTabDelegate, mStripViews, mStripGroupTitles, mStripTabs, focusedView, toLeft);
        return true;
    }

    /* package */ void showTabContextMenuForTesting(
            List<Integer> tabIds, StripLayoutTab anchorTab) {
        showTabContextMenu(tabIds, anchorTab);
    }

    /* package */ void destroyTabContextMenuForTesting() {
        if (mTabContextMenuCoordinator != null) mTabContextMenuCoordinator.destroyMenuForTesting();
    }

    /**
     * retrieves the corresponding group title using the group's collaboration ID then updates or
     * clears the shared state accordingly.
     *
     * @param groupData The shared group data.
     * @param tabGroupSyncService The {@link TabGroupSyncService}
     */
    private void updateOrClearSharedState(
            GroupData groupData, TabGroupSyncService tabGroupSyncService) {
        String collaborationId = groupData.groupToken.collaborationId;
        StripLayoutGroupTitle groupTitle =
                StripLayoutUtils.findGroupTitleByCollaborationId(
                        mStripGroupTitles, collaborationId, tabGroupSyncService);
        updateOrClearSharedState(groupData, groupTitle);
    }

    /**
     * Updates the shared state and avatar face piles for a tab group if it has multiple
     * collaborators. If the group no longer qualifies as a shared group, clears the shared state
     * and removes the avatar.
     *
     * @param groupData The shared group data.
     * @param groupTitle The group title to update or clear shared state.
     */
    private void updateOrClearSharedState(
            @Nullable GroupData groupData, @Nullable StripLayoutGroupTitle groupTitle) {
        if (groupTitle == null) return;
        @GroupSharedState int groupSharedState = TabShareUtils.discernSharedGroupState(groupData);
        if (groupSharedState == GroupSharedState.NOT_SHARED || groupData == null) {
            clearSharedTabGroup(groupTitle);
        } else {
            updateSharedTabGroup(groupData.groupToken.collaborationId, groupTitle);
        }
    }

    /**
     * Updates the tab group shared state if applicable.
     *
     * @param groupTitle The group title to update with the shared tab group state.
     */
    private void updateSharedTabGroupIfNeeded(StripLayoutGroupTitle groupTitle) {
        TabGroupId tabGroupId = groupTitle.getTabGroupId();
        if (shouldEnableGroupSharing()) {
            SavedTabGroup savedTabGroup =
                    mTabGroupSyncService.getGroup(new LocalTabGroupId(tabGroupId));
            if (savedTabGroup == null
                    || savedTabGroup.collaborationId == null
                    || mCollaborationService == null) {
                return;
            }

            GroupData groupData = mCollaborationService.getGroupData(savedTabGroup.collaborationId);
            updateOrClearSharedState(groupData, groupTitle);
        }
    }

    /**
     * Updates the shared state of a tab group, including the avatar face piles and setup
     * notification bubbler for the group title when the group is shared.
     *
     * @param collaborationId The sharing ID associated with the group.
     * @param groupTitle The group title to update with the shared tab group state.
     */
    private void updateSharedTabGroup(String collaborationId, StripLayoutGroupTitle groupTitle) {
        if (mModel == null) return;
        // Setup tab bubbler used for showing notification bubbles for shared tab groups.
        if (groupTitle.getTabBubbler() == null) {
            TabBubbler tabBubbler =
                    new TabBubbler(
                            assertNonNull(mModel.getProfile()),
                            this,
                            ObservableSuppliers.createNonNull(
                                    groupTitle.getTabGroupId().getToken()));
            groupTitle.setTabBubbler(tabBubbler);
            // During copyTabsWithGroupTitles(), the new groupTitle is not yet in
            // mStripGroupTitles; rebuildStripViews() will call
            // showNotificationBubblesForSharedTabGroups() once mStripGroupTitles is populated.
            if (findGroupTitle(groupTitle.getTabGroupId()) == groupTitle) {
                tabBubbler.showAll();
            }
        }

        if (mDataSharingService == null || mCollaborationService == null) return;
        groupTitle.updateSharedTabGroup(
                collaborationId,
                mDataSharingService,
                mCollaborationService,
                (avatarRes) -> {
                    if (mLayerTitleCache == null) return;
                    mLayerTitleCache.registerSharedGroupAvatar(
                            groupTitle.getTabGroupId(), avatarRes);
                },
                () -> updateGroupTextAndSharedState(groupTitle, /* resizeStrip= */ true));
    }

    /**
     * Clear group avatar face piles displayed on group title and other share related group title
     * data.
     *
     * @param groupTitle The groupTitle to clear shared state.
     */
    private void clearSharedTabGroup(StripLayoutGroupTitle groupTitle) {
        groupTitle.clearSharedTabGroup();
        groupTitle.setTabBubbler(null);
        groupTitle.setNotificationBubbleShown(false);
        if (mModel != null) {
            Set<Integer> tabIds = new HashSet<>();
            for (Tab tab : mModel.getTabsInGroup(groupTitle.getTabGroupId())) {
                tabIds.add(tab.getId());
            }
            if (!tabIds.isEmpty()) {
                updateTabStripNotificationBubble(tabIds, /* hasUpdate= */ false);
            }
        }
        if (mLayerTitleCache != null) {
            mLayerTitleCache.removeSharedGroupAvatar(groupTitle.getTabGroupId());
        }
        updateGroupTextAndSharedState(groupTitle, /* resizeStrip= */ true);
    }

    /**
     * Displays notification bubbles for all shared tab groups with recent updates from other
     * collaborators (e.g. tab additions, removals, or changes).
     */
    private void showNotificationBubblesForSharedTabGroups() {
        for (StripLayoutGroupTitle groupTitle : mStripGroupTitles) {
            TabBubbler tabBubbler = groupTitle.getTabBubbler();
            if (tabBubbler != null) {
                tabBubbler.showAll();
            }
        }
    }

    private void getAdjustedAnchorRect(RectProvider anchorRectProvider) {
        getAdjustedAnchorRect(anchorRectProvider, /* includeTopPadding= */ true);
    }

    private void getAdjustedAnchorRect(RectProvider anchorRectProvider, boolean includeTopPadding) {
        StripLayoutUtils.getAdjustedAnchorRect(
                mContext,
                mControlContainer,
                mIncognito,
                mTopPadding,
                anchorRectProvider,
                includeTopPadding);
    }

    private void startReorderMode(
            float x, float y, StripLayoutView interactingView, @ReorderType int reorderType) {
        // Ensure valid tab state.
        if (mModel == null || !mTabStateInitialized) return;
        // Preserve the existing reorder, if any.
        if (mReorderDelegate.getInReorderMode()) return;

        if (interactingView instanceof StripLayoutTab stripTab) {
            // Only continue if the StripLayoutTab is valid (non-dying & non-placeholder).
            if (stripTab.isDying() || stripTab.getTabId() == Tab.INVALID_TAB_ID) return;

            // If the tab is the last in a tab group, treat as a tab group reorder instead.
            Tab tab = assumeNonNull(getTabById(stripTab.getTabId()));
            TabGroupId groupId = tab.getTabGroupId();

            // Ignore multi-selected tabs for now.
            // TODO(crbug.com/552582355): Prevent multi-select from clobbering groups.
            boolean isMultiSelected =
                    mModel.isTabMultiSelected(tab.getId())
                            && mModel.getMultiSelectedTabsCount() > 1;

            if (groupId != null && mModel.getTabCountForGroup(groupId) == 1 && !isMultiSelected) {
                interactingView = assertNonNull(findGroupTitle(groupId));
            }
        }

        finishAnimations();
        mReorderDelegate.startReorderMode(
                mStripViews,
                mStripTabs,
                mStripGroupTitles,
                interactingView,
                new PointF(x, y),
                reorderType);
        updateTouchableRect();
    }

    /**
     * Called on hover enter event.
     *
     * @param x The x coordinate of the position of the hover enter event.
     * @param y The y coordinate of the position of the hover enter event.
     * @param isTrailingButtonHovered Whether a trailing button was hovered.
     */
    public void onHoverEnter(float x, float y, boolean isTrailingButtonHovered) {
        StripLayoutView hoveredView = getViewAtPositionX(x, /* includeGroupTitles= */ true);

        // Hovered into a tab or group title on the strip.
        if (hoveredView != null && !isTrailingButtonHovered) {
            updateLastHoveredView(hoveredView);
            // Check whether the close button on the hovered tab is being hovered on.
            if (hoveredView instanceof StripLayoutTab hoveredTab) {
                StripLayoutTabDelegate.updateTabCloseHoverState(hoveredTab, x, y);
            }
        } else {
            // Check whether the new tab or tab search button is being hovered.
            updateCompositorButtonHoverState(x, y, isTrailingButtonHovered);
        }
        mUpdateHost.requestUpdate();
    }

    /**
     * Called on hover move event.
     *
     * @param x The x coordinate of the position of the hover move event.
     * @param y The y coordinate of the position of the hover move event.
     * @param isTrailingButtonHovered Whether a trailing button was hovered.
     */
    public void onHoverMove(float x, float y, boolean isTrailingButtonHovered) {
        // Check whether the new tab or tab search button is being hovered.
        updateCompositorButtonHoverState(x, y, isTrailingButtonHovered);

        StripLayoutView hoveredView = getViewAtPositionX(x, /* includeGroupTitles= */ true);
        // Hovered into a non-tab/non-group-title region within the strip.
        if (hoveredView == null || isTrailingButtonHovered) {
            clearLastHoveredView();
        } else if (hoveredView == mLastHoveredTab) {
            if (!StripLayoutTabDelegate.updateTabCloseHoverState(mLastHoveredTab, x, y)) return;
        } else if (hoveredView == mLastHoveredGroupTitle) {
            return;
        } else {
            // Hovered from one strip view to another on the strip.
            updateLastHoveredView(hoveredView);
        }
        mUpdateHost.requestUpdate();
    }

    /** Called on hover exit event. */
    public void onHoverExit(boolean inTabStrip) {
        // TODO(crbug.com/419015257): Use inTabStrip to delay resize on tab close from mouse.
        clearLastHoveredView();

        // Clear tab strip button hover state.
        clearCompositorButtonHoverStateIfNotClicked();

        // Trigger a resize, as the pointer has left the strip, and we no longer need to suppress.
        if (!inTabStrip) {
            clearPendingMouseTabClosureState();
            computeAndUpdateTabWidth(/* animate= */ true, /* deferAnimations= */ false);
        }

        mUpdateHost.requestUpdate();
    }

    /**
     * Called when the user performs a scrolling action by a peripheral such as a mouse or trackpad.
     *
     * @param horizontalAxisScroll The horizontal/x value of the scroll, higher means harder scroll.
     * @param verticalAxisScroll The vertical/y value of the scroll, higher means harder scroll.
     */
    public void onScroll(float horizontalAxisScroll, float verticalAxisScroll) {
        // We want mouse scrolls and trackpad scrolls, both vertical and horizontal, to map to
        // scrolling the tab strip. If the user scrolls diagonally, presenting both a
        // horizontal and vertical scroll component, we will defer to the horizontal value. We will
        // scroll by a set amount of dp, regardless of how much 'force' the user scrolls with such
        // as flinging a mouse wheel, i.e. all that matters is the sign of the scroll vector.
        boolean useHorizontalAxisScroll = Math.abs(horizontalAxisScroll) > MathUtils.EPSILON;
        float userScrollDelta = useHorizontalAxisScroll ? horizontalAxisScroll : verticalAxisScroll;
        float tabScrollDelta =
                TypedValue.applyDimension(
                        TypedValue.COMPLEX_UNIT_DIP,
                        Math.signum(userScrollDelta) * SCROLL_SPEED_FACTOR,
                        mContext.getResources().getDisplayMetrics());

        setScrollForScrollingTabStacker(
                tabScrollDelta,
                useHorizontalAxisScroll,
                /* shouldAnimate= */ true,
                LayoutManagerImpl.time());
        mUpdateHost.requestUpdate();
    }

    /** Clears the hover state and requests a UI update if a strip view was being hovered. */
    protected void clearHoverState() {
        if (clearLastHoveredView()) {
            mUpdateHost.requestUpdate();
        }
    }

    /** Check whether the new tab or tab search button is being hovered. */
    private void updateCompositorButtonHoverState(
            float x, float y, boolean isTrailingButtonHovered) {
        boolean isNewTabHovered =
                !isTrailingButtonHovered && mNewTabButton.checkClickedOrHovered(x, y);
        boolean isTabSearchHovered =
                !isTrailingButtonHovered
                        && !isNewTabHovered
                        && mTabSearchButton.checkClickedOrHovered(x, y);

        if (!isNewTabHovered) {
            mNewTabButton.setHovered(false);
        }
        if (!isTabSearchHovered) {
            mTabSearchButton.setHovered(false);
        }

        // Hover highlights can be observed on multiple buttons. To address this, we allow only one
        // button to be hovered at a time.
        if (isNewTabHovered) {
            mNewTabButton.setHovered(true);
        } else if (isTabSearchHovered) {
            mTabSearchButton.setHovered(true);
        }
    }

    /** Clear button hover state */
    private void clearCompositorButtonHoverStateIfNotClicked() {
        mNewTabButton.setHovered(false);
        mTabSearchButton.setHovered(false);
    }

    void setTabHoverCardView(TabHoverCardView tabHoverCardView) {
        mTabHoverCardView = tabHoverCardView;
        // If onHoverEnter was already processed before this method call, show card now.
        if (mLastHoveredTab != null && !mTabHoverCardView.isShown()) {
            showHoverCardView(/* isDelayedCall= */ false);
        }
    }

    void setTabGroupHoverCardView(TabGroupHoverCardView tabGroupHoverCardView) {
        mTabGroupHoverCardView = tabGroupHoverCardView;
        // If onHoverEnter was already processed before this method call, show card now.
        if (mLastHoveredGroupTitle != null && !mTabGroupHoverCardView.isShown()) {
            showHoverCardView(/* isDelayedCall= */ false);
        }
    }

    @Nullable TabHoverCardView getTabHoverCardViewForTesting() {
        return mTabHoverCardView;
    }

    @Nullable TabGroupHoverCardView getTabGroupHoverCardViewForTesting() {
        return mTabGroupHoverCardView;
    }

    void setLastHoveredTabForTesting(StripLayoutTab tab) {
        mLastHoveredTab = tab;
        mTabDelegate.setIsTabHovered(tab, true);
    }

    @Nullable StripLayoutTab getLastHoveredTab() {
        return mLastHoveredTab;
    }

    @Nullable StripLayoutGroupTitle getLastHoveredGroupTitleForTesting() {
        return mLastHoveredGroupTitle;
    }

    void setTabGroupContextMenuCoordinatorForTesting(
            TabGroupContextMenuCoordinator tabGroupContextMenuCoordinator) {
        mTabGroupContextMenuCoordinator = tabGroupContextMenuCoordinator;
    }

    @SuppressWarnings("NullAway")
    void setTabContextMenuCoordinatorForTesting(
            TabContextMenuCoordinator tabGroupContextMenuCoordinator) {
        mTabContextMenuCoordinator = tabGroupContextMenuCoordinator;
        ResettersForTesting.register(() -> mTabContextMenuCoordinator = null);
    }

    @SuppressWarnings("NullAway")
    void setTabStripContextMenuCoordinatorForTesting(
            TabStripContextMenuCoordinator tabStripContextMenuCoordinator) {
        mTabStripContextMenuCoordinator = tabStripContextMenuCoordinator;
        ResettersForTesting.register(() -> mTabStripContextMenuCoordinator = null);
    }

    private boolean clearLastHoveredView() {
        return clearLastHoveredView(/* nextHoveredTab= */ null);
    }

    private boolean clearLastHoveredView(@Nullable StripLayoutTab nextHoveredTab) {
        if (mLastHoveredTab == null && mLastHoveredGroupTitle == null) {
            return false;
        }
        if (mLastHoveredTab != null) {
            StripLayoutTab oldHoveredTab = mLastHoveredTab;
            mLastHoveredTab = null;
            boolean isSameSplit =
                    nextHoveredTab != null
                            && oldHoveredTab != nextHoveredTab
                            && StripLayoutUtils.areTabsInSameSplit(oldHoveredTab, nextHoveredTab);
            if (isSameSplit) {
                // Keep both split halves hovered across the inner seam; only clear close-button
                // hover on the previously hovered pane.
                oldHoveredTab.setCloseHovered(/* closeHovered= */ false);
            } else {
                setIsTabHovered(oldHoveredTab, /* isHovered= */ false);
            }
        }
        mLastHoveredGroupTitle = null;
        // Hide hover card view.
        mStripTabEventHandler.removeMessages(MESSAGE_HOVER_CARD);
        // Hover card view can be null if hover event was processed before view inflation completes.
        if (mTabHoverCardView != null) {
            if (mTabHoverCardView.isShown()) {
                mLastHoverCardExitTime = SystemClock.uptimeMillis();
            }
            mTabHoverCardView.hide();
        }
        if (mTabGroupHoverCardView != null) {
            if (mTabGroupHoverCardView.isShown()) {
                mLastHoverCardExitTime = SystemClock.uptimeMillis();
            }
            mTabGroupHoverCardView.hide();
        }
        return true;
    }

    @VisibleForTesting
    void updateLastHoveredView(@Nullable StripLayoutView hoveredView) {
        if (hoveredView == null) return;

        // Do not apply tab hover state during strip animations (e.g. post-closure resize) or when
        // hovering into a view hidden behind the model selector button.
        boolean canHoverNewView =
                (mRunningAnimator == null || !mRunningAnimator.isRunning())
                        && !isViewCompletelyHidden(hoveredView);
        StripLayoutTab nextHoveredTab =
                canHoverNewView && hoveredView instanceof StripLayoutTab tab ? tab : null;

        clearLastHoveredView(nextHoveredTab);
        if (!canHoverNewView) return;

        float width;
        if (nextHoveredTab != null) {
            mLastHoveredTab = nextHoveredTab;
            setIsTabHovered(nextHoveredTab, /* isHovered= */ true);
            width = nextHoveredTab.getWidth();
        } else if (hoveredView instanceof StripLayoutGroupTitle hoveredGroupTitle) {
            mLastHoveredGroupTitle = hoveredGroupTitle;
            width = hoveredGroupTitle.getPaddedWidth();
        } else {
            return;
        }

        // Show the hover card.
        // Just in case, cancel the previous delayed hover card event.
        mStripTabEventHandler.removeMessages(MESSAGE_HOVER_CARD);
        if (shouldShowHoverCardImmediately()) {
            showHoverCardView(/* isDelayedCall= */ false);
        } else {
            mStripTabEventHandler.sendEmptyMessageDelayed(
                    MESSAGE_HOVER_CARD, getHoverCardDelay(width));
        }
    }

    private boolean shouldShowHoverCardImmediately() {
        if (CompositorAnimationHandler.isInTestingMode()) {
            return true;
        }
        if (mLastHoverCardExitTime == INVALID_TIME) {
            return false;
        }

        long elapsedTime = SystemClock.uptimeMillis() - mLastHoverCardExitTime;
        return elapsedTime <= SHOW_HOVER_CARD_WITHOUT_DELAY_TIME_BUFFER;
    }

    @VisibleForTesting
    int getHoverCardDelay(float tabWidth) {
        return HoverCardView.getHoverCardDelay(
                tabWidth, StripLayoutUtils.getMinTabWidthDp(), MAX_TAB_WIDTH_DP);
    }

    private void showHoverCardView(boolean isDelayedCall) {
        // Don't allow the hovercard to show when any context menu is already showing.
        if (isViewContextMenuShowing()) return;

        if (mLastHoveredTab != null) {
            showTabHoverCardView(mLastHoveredTab, isDelayedCall);
        } else if (mLastHoveredGroupTitle != null) {
            showTabGroupHoverCardView(mLastHoveredGroupTitle);
        }
    }

    private void showTabHoverCardView(StripLayoutTab hoveredTab, boolean isDelayedCall) {
        if (isActiveTab(hoveredTab.getTabId())) {
            return;
        }
        // TODO(crbug.com/396683827): If there are no calls with unexpectedly null
        // mTabHoverCardView, the early null-check return and histogram should be removed.
        if (mTabHoverCardView == null) {
            RecordHistogram.recordBooleanHistogram(
                    NULL_TAB_HOVER_CARD_VIEW_SHOW_DELAYED_HISTOGRAM_NAME, isDelayedCall);
            return;
        }

        if (mModel == null) return;

        int hoveredTabIndex = findIndexForTab(hoveredTab.getTabId());
        float[] position =
                StripLayoutUtils.getHoverCardPosition(
                        mTabHoverCardView,
                        isActiveTab(hoveredTab.getTabId()),
                        hoveredTab.getDrawX(),
                        hoveredTab.getWidth(),
                        mHeight,
                        mTopPadding);
        mTabHoverCardView.show(mModel.getTabAt(hoveredTabIndex), position[0], position[1]);
    }

    private void showTabGroupHoverCardView(StripLayoutGroupTitle hoveredGroupTitle) {
        if (mTabGroupHoverCardView == null) {
            return;
        }
        if (!mTabGroupHoverCardView.bindData(hoveredGroupTitle.getTabGroupId().getToken())) {
            return;
        }
        float[] position =
                StripLayoutUtils.getHoverCardPosition(
                        mTabGroupHoverCardView,
                        /* isActiveTab= */ true,
                        hoveredGroupTitle.getPaddedX(),
                        hoveredGroupTitle.getPaddedWidth(),
                        mHeight,
                        mTopPadding);
        mTabGroupHoverCardView.show(position[0], position[1]);
    }

    private Animator getViewWidthAnimator(StripLayoutView view, float targetWidth, int duration) {
        return CompositorAnimator.ofFloatProperty(
                mUpdateHost.getAnimationHandler(),
                view,
                StripLayoutView.WIDTH,
                view.getWidth(),
                targetWidth,
                duration);
    }

    private List<Animator> getTabClosingAnimators() {
        // Dying tabs are animated to an effective width of 0 in the resize flow.
        List<Animator> tabClosingAnimators =
                computeAndUpdateTabWidth(/* animate= */ true, /* deferAnimations= */ true);
        return tabClosingAnimators == null ? new ArrayList<>() : tabClosingAnimators;
    }

    private void resizeStripOnTabClose() {
        List<Animator> tabStripAnimators = new ArrayList<>();

        // 1. Add tabs expanding animators to expand remaining tabs to fill scrollable area.
        List<Animator> tabExpandAnimators = computeAndUpdateTabWidth(true, true);
        if (tabExpandAnimators != null) tabStripAnimators.addAll(tabExpandAnimators);

        // 2. Calculate new scroll offset and idealX for tab offset animation.
        updateScrollOffsetLimits();
        computeIdealViewPositions();

        // 3. Animate the tabs sliding to their idealX.
        for (int i = 0; i < mStripViews.length; ++i) {
            final StripLayoutView view = mStripViews[i];
            if (view.getDrawX() == view.getIdealX()) {
                // Don't animate views that won't change location.
                continue;
            } else if (isViewCompletelyHidden(view) && willViewBeCompletelyHidden(view)) {
                // Don't animate views that won't be seen by the user (i.e. not currently visible
                // and won't be visible after moving) - just set the draw X immediately.
                view.setDrawX(view.getIdealX());
                continue;
            }

            CompositorAnimator drawXAnimator =
                    CompositorAnimator.ofFloatProperty(
                            mUpdateHost.getAnimationHandler(),
                            view,
                            StripLayoutView.X_OFFSET,
                            view.getDrawX() - view.getIdealX(),
                            0.f,
                            ANIM_TAB_DRAW_X_MS);
            tabStripAnimators.add(drawXAnimator);
        }
        startAnimations(tabStripAnimators);
    }

    /**
     * Called on click. This is called before the onUpOrCancel event.
     *
     * @param time The event timestamp in {@link SystemClock#uptimeMillis()} ms, or 0 if
     *     unavailable.
     * @param x The x coordinate of the position of the click.
     * @param y The y coordinate of the position of the click.
     * @param buttons State of all buttons that were pressed when onDown was invoked.
     * @param modifiers State of all Meta/Modifier keys that are pressed.
     */
    public void click(long time, float x, float y, int buttons, int modifiers) {
        StripLayoutView clickedView = determineClickedView(x, y, buttons);
        clearLastHoveredView();
        if (clickedView == null) {
            if (MotionEventUtils.isSecondaryClick(buttons)) {
                // A right click on empty strip space or the new tab button (where
                // determineClickedView returns null for secondary clicks) should trigger the strip
                // context menu.
                showTabStripContextMenu(x, y);
            }
            return;
        }
        if (MotionEventUtils.isSecondaryClick(buttons)) {
            showContextMenu(clickedView);
        } else {
            clickedView.handleClick(time, buttons, modifiers);
        }
    }

    /**
     * Called on up or cancel touch events. This is called after the click and fling event if any.
     *
     * @param eventTimeMs The {@link MotionEvent#getEventTime()} timestamp in {@link
     *     SystemClock#uptimeMillis()} timebase, or 0 if unavailable.
     */
    public void onUpOrCancel(long eventTimeMs) {
        /* 1. Stop any reordering that is happening. For Android drag&drop, this method is invoked
         * immediately after View#startDrag to stop ongoing gesture events. Do not stop reorder in
         * this case.
         */
        if (!isViewDraggingInProgress()) stopReorderMode(false);

        // 2. Reset state
        resetTabCloseButtonPressedState();
        if (mNewTabButton.onUpOrCancel()) {
            handleNewTabClick(NewTabSource.BUTTON, eventTimeMs);
        }
        if (mTabSearchButton.onUpOrCancel()) {
            handleTabSearchClick();
        }
        mIsStripScrollInProgress = false;
        mWasVerticalTabsIphShowingOnDown = false;
        resetDelayedReorderState();
    }

    @Override
    public void onClick(
            long time, StripLayoutView view, int motionEventButtonState, int modifiers) {
        if (view instanceof StripLayoutTab tab) {
            handleTabClick(tab, modifiers);
            return;
        } else if (view instanceof StripLayoutGroupTitle groupTitle) {
            handleGroupTitleClick(groupTitle);
        } else if (view instanceof CompositorButton button) {
            if (button.getType() == ButtonType.NEW_TAB) {
                handleNewTabClick(NewTabSource.BUTTON, time);
            } else if (button.getType() == ButtonType.TAB_SEARCH) {
                handleTabSearchClick();
            } else if (button.getType() == ButtonType.TAB_CLOSE) {
                if (button.getParentView() instanceof StripLayoutTab stripTab) {
                    handleCloseButtonClick(stripTab, motionEventButtonState);
                }
                return;
            }
        }
        // If multi-selection is active, any click on the tab strip that is not a tab should clear
        // the selection.
        mMultiSelectHelper.clearMultiSelection(
                mModel, /* clearAnchor= */ true, /* notifyObservers= */ true);
    }

    @Override
    public void onLongClick(StripLayoutView view) {
        showContextMenu(view);
    }

    private void handleTabSearchClick() {
        mLeadingButtonDelegate.onTabSearchClicked();
    }

    @Override
    public void onKeyboardFocus(boolean isFocused, StripLayoutView view) {
        if (!isFocused) return;
        bringViewToVisibleArea(
                view,
                LayoutManagerImpl.time(),
                /* animate= */ !AccessibilityState.prefersReducedMotion());
        mUpdateHost.requestUpdate();
    }

    @Override
    public void onAccessibilityFocus(StripLayoutView view) {
        bringViewToVisibleArea(
                view,
                LayoutManagerImpl.time(),
                /* animate= */ !AccessibilityState.prefersReducedMotion());
        mUpdateHost.requestUpdate();
    }

    /**
     * Shows the context menu originating at {@code clickedView}, and returns {@code true} if a
     * context menu was shown. (Note: this will return {@code false} if there is no context menu to
     * be shown at {@code clickedView}.)
     *
     * @param clickedView The view for which to show a context menu.
     * @return Whether a context menu was shown.
     */
    private boolean showContextMenu(StripLayoutView clickedView) {
        if (clickedView == null) return false;
        boolean isCloseButtonClicked =
                clickedView instanceof CompositorButton button
                        && button.getType() == ButtonType.TAB_CLOSE;
        if (isCloseButtonClicked || clickedView instanceof StripLayoutTab) {
            StripLayoutTab clickedTab;
            if (isCloseButtonClicked) {
                clickedTab =
                        assumeNonNull(
                                (StripLayoutTab) ((CompositorButton) clickedView).getParentView());
            } else {
                clickedTab = (StripLayoutTab) clickedView;
            }
            int tabId = clickedTab.getTabId();
            if (mModel == null || clickedTab.isDying() || tabId == Tab.INVALID_TAB_ID) {
                return false;
            }
            Tab tab = mModel.getTabById(tabId);
            if (tab == null || tab.isClosing()) return false;
            // The current tab is always multi selected. So we need to check if there are more tabs
            // in multi-selection.
            if (mModel.isTabMultiSelected(tabId) && mModel.getMultiSelectedTabsCount() > 1) {
                showTabContextMenu(getMultiSelectedTabIds(), clickedTab);
            } else {
                mModel.clearMultiSelection(/* notifyObservers= */ true);
                showTabContextMenu(Collections.singletonList(tabId), clickedTab);
            }
            return true;
        } else if (clickedView instanceof StripLayoutGroupTitle groupTitle) {
            if (mModel != null) {
                mModel.clearMultiSelection(/* notifyObservers= */ true);
            }
            showTabGroupContextMenu(groupTitle, /* shouldWaitForUpdate= */ false);
            return true;
        } else if (clickedView instanceof CompositorButton button
                && button.getType() == ButtonType.NEW_TAB) {
            showTabStripContextMenu(button.getDrawX(), button.getDrawY() + mTopPadding);
            return true;
        }
        return false;
    }

    /**
     * Shows the context menu originating at strip coordinates ({@code xDp}, {@code yDp}) to handle
     * a long-press or right-click event at this position. The coordinates are assumed to lie on the
     * empty space of the tab strip or on the new tab button. For context menus associated with
     * gestures on a {@link StripLayoutView}, see {@link #showContextMenu(StripLayoutView)}.
     *
     * @param xDp The x coordinate of the position of the gesture event.
     * @param yDp The y coordinate of the position of the gesture event.
     */
    private void showTabStripContextMenu(float xDp, float yDp) {
        if (mModel == null) return;
        if (mTabStripContextMenuCoordinator == null) {
            mTabStripContextMenuCoordinator =
                    TabStripContextMenuCoordinator.createContextMenuCoordinator(
                            mModel,
                            mMultiInstanceManager,
                            mWindowAndroid,
                            mSnackbarManager,
                            () ->
                                    handleNewTabClick(
                                            NewTabSource.EMPTY_SPACE_CONTEXT_MENU, INVALID_TIME),
                            mCanActivateTabLayoutToggleMenuSupplier,
                            TabStripLayoutType.HORIZONTAL,
                            /* onMenuDismissedCallback= */ null);
        }

        // Determine the anchor view rect to position the menu.
        float dpToPx = mContext.getResources().getDisplayMetrics().density;
        RectProvider anchorRectProvider = new RectProvider();
        int tabWidthPx = Math.round(mCachedTabWidthSupplier.get() * dpToPx);
        anchorRectProvider.setRect(
                new Rect(
                        Math.round(xDp * dpToPx),
                        Math.round(yDp * dpToPx),
                        Math.round(xDp * dpToPx) + tabWidthPx,
                        Math.round(yDp * dpToPx)));
        getAdjustedAnchorRect(anchorRectProvider, /* includeTopPadding= */ false);

        var activity = assertNonNull(mWindowAndroid.getActivity().get());
        mTabStripContextMenuCoordinator.showMenu(
                anchorRectProvider, assumeNonNull(mModel).isIncognito(), activity);
    }

    private List<Integer> getMultiSelectedTabIds() {
        StripLayoutUtils.recordTabMultiSelectionTabCount(mModel);
        if (mModel == null) return new ArrayList<>();
        List<Integer> multiSelectedTabIds = mModel.getOrderedMultiSelectedTabIds();
        assert multiSelectedTabIds.size() == mModel.getMultiSelectedTabsCount()
                : "Count of multi selected tabs don't match.";
        assert multiSelectedTabIds.size() >= 2 : "Too few tabs in multi selection";
        return multiSelectedTabIds;
    }

    /**
     * Processes a click event on a tab, dispatching to the appropriate multi-select handler based
     * on the keyboard modifier state. This serves as the main entry point for all multi-selection
     * click logic.
     *
     * @param tab The {@link StripLayoutTab} that was clicked by the user.
     * @param modifiers The active keyboard modifiers from the {@link MotionEvent#getMetaState()}.
     */
    private void handleTabClick(StripLayoutTab tab, int modifiers) {
        if (tab == null || tab.isDying() || mModel == null) return;

        if (!mMultiSelectHelper.handleTabClick(mModel, tab.getTabId(), modifiers)) {
            selectTab(tab);
        }

        mRenderHost.requestRender();
    }

    private void selectTabById(int tabId) {
        if (mModel == null) return;
        StripLayoutTab tab = findTabById(tabId);
        if (tab != null && !tab.isDying()) {
            selectTab(tab);
        }
    }

    /**
     * Sets the given tab as the currently active tab in the TabModel and records relevant usage
     * metrics.
     *
     * @param tab The tab to select.
     */
    private void selectTab(StripLayoutTab tab) {
        if (tab == null || tab.isDying() || mModel == null) return;
        RecordUserAction.record("MobileTabSwitched.TabletTabStrip");
        recordTabSwitchTimeHistogram();
        Tab modelTab = mModel.getTabById(tab.getTabId());
        // Early return, since placeholder tabs are known to not have tab ids.
        if (modelTab == null) return;
        TabModelUtils.setIndex(mModel, mModel.indexOf(modelTab));
    }

    /**
     * Toggles multiselection on the keyboard focused tab.
     *
     * @return Whether the multiselect action was successfully performed.
     */
    public boolean multiselectKeyboardFocusedItem() {
        @Nullable StripLayoutView focusedView = getKeyboardFocusedView();
        if (focusedView instanceof StripLayoutTab tab) {
            if (tab.isDying()) return false;
            mMultiSelectHelper.multiselectKeyboardFocusedItem(mModel, tab.getTabId());
            return true;
        }
        return false;
    }

    int getAnchorTabIdForTesting() {
        return mMultiSelectHelper.getAnchorTabIdForTesting();
    }

    private void handleGroupTitleClick(StripLayoutGroupTitle groupTitle) {
        if (groupTitle == null || mModel == null) return;

        TabGroupId tabGroupId = groupTitle.getTabGroupId();
        boolean isCollapsed = mModel.getTabGroupCollapsed(tabGroupId);
        assert isCollapsed == groupTitle.isCollapsed();

        boolean newCollapsedState = !isCollapsed;
        if (newCollapsedState) {
            RecordUserAction.record("Android.TabStrip.TabGroupCollapsed");
        } else {
            RecordUserAction.record("Android.TabStrip.TabGroupExpanded");
        }
        mModel.setTabGroupCollapsed(tabGroupId, newCollapsedState, /* animate= */ true);
    }

    @Nullable Long takeLastNtbInteractionTimeMs() {
        Long time = mLastNtbInteractionTimeMs;
        mLastNtbInteractionTimeMs = null;
        return time;
    }

    private void handleNewTabClick(@NewTabSource int source, long eventTimeMs) {
        if (mModel == null || mTabCreator == null) return;

        switch (source) {
            case NewTabSource.BUTTON:
                RecordUserAction.record("MobileToolbarNewTab");
                mLastNtbInteractionTimeMs = eventTimeMs > 0 ? eventTimeMs : null;
                break;
            case NewTabSource.EMPTY_SPACE_CONTEXT_MENU:
                RecordUserAction.record("Android.TabStripMenu.NewTab");
                break;
            default:
                assert false : "Unexpected @NewTabSource.";
                break;
        }
        if (!mModel.isIncognito()) mModel.commitAllTabClosures();
        TabCreatorUtil.launchNtp(mTabCreator);
    }

    /**
     * Closes the given {@link StripLayoutTab}'s matching {@link Tab} in the underlying {@link
     * TabModel}. If successful, {@link #multipleTabsClosed} will eventually be called, which will
     * kick off the tab closure animation.
     *
     * @param tab the {@link StripLayoutTab} to close.
     * @param motionEventButtonState {@link MotionEvent#getButtonState()} at the moment of the click
     *     if the click is detected via motion events; otherwise, this parameter is {@link
     *     MotionEventUtils#MOTION_EVENT_BUTTON_NONE}.
     */
    @VisibleForTesting
    void handleCloseButtonClick(StripLayoutTab tab, int motionEventButtonState) {
        // Invalid if the TabModel/Filter are not ready.
        if (mModel == null) return;

        // Check if the tab is valid and not already closing.
        if (tab.isDying() || tab.getTabId() == Tab.INVALID_TAB_ID) return;

        int tabId = tab.getTabId();
        Tab realTab = getTabById(tabId);
        // Guard against stale tab views whose backing Tab has already left TabModel.
        if (realTab == null) return;

        RecordUserAction.record("MobileToolbarCloseTab");
        TabGroupId tabGroupId = realTab.getTabGroupId();

        // Set mouse tab closure state.
        if (MotionEventUtils.isPrimaryButton(motionEventButtonState)
                || MotionEventUtils.isTertiaryButton(motionEventButtonState)) {
            mPendingMouseTabClosure = true;
            boolean pendingClosureIsEndMostTab = isEndMostTab(tabId);
            if (pendingClosureIsEndMostTab) {
                // Store the properties since the tab may be removed by the time we're resizing. We
                // can't infer the width from #getUnpinnedTabWidth when we're resizing, since we
                // might call #computeAndUpdateTabWidth multiple times, changing the cached width.
                mClosingEndMostTabDrawX = tab.getDrawX();
                mClosingEndMostTabWidth = tab.getWidth();
            }
        }

        // Prepare close params.
        StripTabModelActionListener listener = null;
        if (tabGroupId != null) {
            listener =
                    new StripTabModelActionListener(
                            tabGroupId,
                            ActionType.CLOSE,
                            mGroupIdToHideSupplier,
                            mControlContainer,
                            /* beforeSyncDialogRunnable= */ null,
                            /* onSuccess= */ null);
        }

        boolean allowUndo = TabClosureParamsUtils.shouldAllowUndo(motionEventButtonState);
        TabClosureParams.Builder paramsBuilder =
                TabClosureParams.closeTab(realTab)
                        .allowUndo(allowUndo)
                        .tabClosingSource(TabClosingSource.TABLET_TAB_STRIP);

        TabRemover tabRemover = mModel.getTabRemover();
        tabRemover.closeTabs(paramsBuilder.build(), /* allowDialog= */ true, listener);
    }

    private void clearPendingMouseTabClosureState() {
        mPendingMouseTabClosure = false;
        mClosingEndMostTabDrawX = null;
        mClosingEndMostTabWidth = null;
    }

    private void clearClosingGroupTitleState(TabGroupId tabGroupId) {
        StripLayoutGroupTitle groupTitle = findGroupTitle(tabGroupId);
        if (groupTitle != null) groupTitle.setTabBubbler(null);
        releaseResourcesForGroupTitle(tabGroupId);
        if (Objects.equals(tabGroupId, mGroupIdToHideSupplier.get())) {
            // Clear the hidden group ID if the group has been removed from the model.
            mGroupIdToHideSupplier.set(null);
        }
    }

    private @Nullable StripLayoutView determineClickedView(float x, float y, int buttons) {
        StripLayoutView view = hitTest(x, y, buttons);
        // Resets the pressed state of the clicked button.
        if (view == mNewTabButton) mNewTabButton.click(x, y, buttons);
        if (view == mTabSearchButton) mTabSearchButton.click(x, y, buttons);
        return view;
    }

    /** Returns the view that a click at ({@code x}, {@code y}) reaches, without side effects. */
    private @Nullable StripLayoutView hitTest(float x, float y, int buttons) {
        boolean isTouchOrPrimary = MotionEventUtils.isTouchOrPrimaryButton(buttons);
        if (isTouchOrPrimary && mNewTabButton.checkClickedOrHovered(x, y)) return mNewTabButton;
        if (isTouchOrPrimary && mTabSearchButton.checkClickedOrHovered(x, y)) {
            return mTabSearchButton;
        }
        StripLayoutView view = getViewAtPositionX(x, true);
        if (view instanceof StripLayoutTab clickedTab) {
            if (clickedTab.checkCloseHitTest(x, y) || MotionEventUtils.isTertiaryButton(buttons)) {
                return clickedTab.getCloseButton();
            }
            return clickedTab;
        }
        return view;
    }

    private void recordTabSwitchTimeHistogram() {
        if (mTabScrollStartTime == null || mMostRecentTabScroll == null) return;

        long endTime = SystemClock.elapsedRealtime();
        long duration = endTime - mTabScrollStartTime;
        long timeFromLastInteraction = endTime - mMostRecentTabScroll;

        // Discard sample if last scroll was over the max allowed interval.
        if (timeFromLastInteraction <= TAB_SWITCH_METRICS_MAX_ALLOWED_SCROLL_INTERVAL) {
            RecordHistogram.deprecatedRecordMediumTimesHistogram(
                    "Android.TabStrip.TimeToSwitchTab", duration);
        }

        mTabScrollStartTime = null;
        mMostRecentTabScroll = null;
    }

    /** Returns Whether or not the tabs are moving. */
    public boolean isAnimatingForTesting() {
        return (mRunningAnimator != null && mRunningAnimator.isRunning())
                || mCloseAnimationsRequested
                || !mQueuedAnimators.isEmpty()
                || !mScrollDelegate.isFinished();
    }

    @Override
    public CompositorAnimationHandler getAnimationHandler() {
        return mUpdateHost.getAnimationHandler();
    }

    @Override
    public void finishAnimations() {
        finishAnimations(/* startQueuedCloseAnimations= */ true);
    }

    /**
     * Finishes any outstanding animations.
     *
     * @param startQueuedCloseAnimations True iff we should try to queue any close animations.
     *     Should only be false when calling from the closure flow. Most, if not all, other
     *     call-sites want this to be true to avoid interacting with stale StripLayoutTab state.
     */
    private void finishAnimations(boolean startQueuedCloseAnimations) {
        // Start any queued animations. This will ensure that their end state is reached, and any
        // listeners are triggered accordingly.
        if (startQueuedCloseAnimations) queueCloseAnimationsIfAny();
        startQueuedAnimationsIfAny();
        // Force any outstanding animations to finish. Need to recurse as some animations (like the
        // multi-step tab close animation) kick off another animation once the first ends.
        while (mRunningAnimator != null && mRunningAnimator.isRunning()) {
            mRunningAnimator.end();
        }
        mRunningAnimator = null;
        for (StripLayoutTab tab : mStripTabs) {
            tab.finishAnimations();
        }
    }

    @Override
    public void startAnimations(
            @Nullable List<Animator> animationList, @Nullable AnimatorListener listener) {
        AnimatorSet set = getAnimatorSet(animationList, listener);
        finishAnimations();
        setAndStartRunningAnimator(set);
    }

    private void startAnimations(List<Animator> animationList) {
        startAnimations(animationList, /* listener= */ null);
    }

    private void setAndStartRunningAnimator(Animator animator) {
        mRunningAnimator = animator;
        mRunningAnimator.addListener(
                new AnimatorListenerAdapter() {
                    @Override
                    public void onAnimationEnd(Animator animation) {
                        // Clear any persisting tab hover state after tab strip animations have
                        // ended. This is to prevent the hover state from sticking after an action
                        // on the strip, including and not limited to tab closure and tab
                        // reordering.
                        clearHoverState();
                    }
                });
        mRunningAnimator.start();
    }

    @Override
    public void queueAnimations(
            @Nullable List<Animator> animationList, @Nullable AnimatorListener listener) {
        AnimatorSet set = getAnimatorSet(animationList, listener);
        mQueuedAnimators.add(set);
        // The queued animators get started in the next #updateLayout call. Request an update here
        // to ensure that we get one of these calls.
        mUpdateHost.requestUpdate();
    }

    private void requestCloseAnimations() {
        // TODO(crbug.com/450076798): Unify closing tabs + closing group titles logic.
        // Set initial state before finishing animations, since ending an in-progress close
        // animation synchronously clears mClosingTabs and mClosingGroupTitles.
        for (StripLayoutView view : mClosingTabs) view.setIsDying(true);
        for (StripLayoutView view : mClosingGroupTitles) view.setIsDying(true);

        mCloseAnimationsRequested = true;
        if (!mSelected) {
            // Intentionally called after mCloseAnimationsRequested is set to true. This is so the
            // #queueCloseAnimationsIfAny call in #finishAnimations will succeed in queueing the
            // close animations. They are then immediately finished in the same #finishAnimations
            // call. This resets mCloseAnimationsRequested back to false as expected.
            finishAnimations();
        } else {
            // Passes startQueuedCloseAnimations as false to prevent clobbering the close animations
            // for any other simultaneously removed views.
            finishAnimations(/* startQueuedCloseAnimations= */ false);

            mUpdateHost.requestUpdate();
        }
    }

    private void queueCloseAnimationsIfAny() {
        if (!mCloseAnimationsRequested) return;
        mCloseAnimationsRequested = false;

        // Create animators.
        List<Animator> animationList = getTabClosingAnimators();
        for (StripLayoutGroupTitle groupTitle : mClosingGroupTitles) {
            animationList.add(
                    getViewWidthAnimator(groupTitle, mGroupTitleOverlapWidth, ANIM_TAB_CLOSED_MS));
        }

        // Queue the animations.
        queueAnimations(
                animationList,
                new AnimatorListenerAdapter() {
                    @Override
                    public void onAnimationEnd(Animator animation) {
                        rebuildStripTabs(/* deferAnimations= */ false);
                        clearStateOnCloseAnimationsEnd();
                    }
                });
    }

    private void clearStateOnCloseAnimationsEnd() {
        for (StripLayoutGroupTitle groupTitle : mClosingGroupTitles) {
            clearClosingGroupTitleState(groupTitle.getTabGroupId());
        }
        clearPendingMouseTabClosureState();
        mClosingTabs.clear();
        mClosingGroupTitles.clear();
    }

    private boolean hasPendingOrRunningCloseAnimations() {
        return mCloseAnimationsRequested
                || !mClosingTabs.isEmpty()
                || !mClosingGroupTitles.isEmpty();
    }

    private AnimatorSet getAnimatorSet(
            @Nullable List<Animator> animationList, @Nullable AnimatorListener listener) {
        AnimatorSet set = new AnimatorSet();
        set.playTogether(animationList);
        if (listener != null) set.addListener(listener);
        return set;
    }

    private void startQueuedAnimationsIfAny() {
        if (!mQueuedAnimators.isEmpty()) {
            // We need to clone and clear mQueuedAnimators to prevent an infinite-loop when we try
            // to #finishAnimations in #startAnimations below.
            List<Animator> queuedAnimators = new ArrayList<>(mQueuedAnimators);
            mQueuedAnimators.clear();
            startAnimations(queuedAnimators);
        }
    }

    @Override
    public void finishAnimationsAndPushTabUpdates() {
        finishAnimationsAndCloseDyingTabs();
    }

    /**
     * Finishes any outstanding animations.
     *
     * <p>TODO(crbug.com/503472587): Remove this method and just call #finishAnimations.
     */
    private void finishAnimationsAndCloseDyingTabs() {
        if (mRunningAnimator != null || mCloseAnimationsRequested || !mQueuedAnimators.isEmpty()) {
            finishAnimations();
        }
    }

    private void updateSpinners(long time) {
        long diff = time - mLastSpinnerUpdate;
        float degrees = diff * SPINNER_DPMS;
        boolean tabHasSpinner = false;
        for (int i = 0; i < mStripTabs.length; i++) {
            StripLayoutTab tab = mStripTabs[i];
            // TODO(clholgat): Only update if the tab is visible.
            if (tab.isLoading()) {
                tab.addLoadingSpinnerRotation(degrees);
                tabHasSpinner = true;
            }
            if (tab.getAlertState() == TabAlert.ACTOR_ACCESSING) {
                tab.addAlertIndicatorOverlayRotation(degrees);
                tabHasSpinner = true;
            }
        }
        mLastSpinnerUpdate = time;
        if (tabHasSpinner) {
            mStripTabEventHandler.removeMessages(MESSAGE_UPDATE_SPINNER);
            mStripTabEventHandler.sendEmptyMessageDelayed(
                    MESSAGE_UPDATE_SPINNER, SPINNER_UPDATE_DELAY_MS);
        }
    }

    @VisibleForTesting
    void updateScrollOffsetLimits() {
        mScrollDelegate.updateScrollOffsetLimits(
                mStripViews,
                mWidth,
                mLeftMargin,
                mRightMargin,
                getUnpinnedTabWidth(),
                TAB_OVERLAP_WIDTH_DP,
                mGroupTitleOverlapWidth);
    }

    /**
     * Rebuilds the list of {@link StripLayoutTab}s based on the {@link TabModel}. Reuses strip tabs
     * that still exist in the model. Sets tabs at their new position and animates any width
     * changes, unless a multi-step close is running. Requests a layout update.
     *
     * @param deferAnimations Whether or not the resultant width changes should automatically run,
     *     or returned as a list to be kicked off simultaneously with other animations.
     * @return The list of width {@link Animator}s to run, if any.
     */
    private @Nullable List<Animator> rebuildStripTabs(boolean deferAnimations) {
        if (mModel == null) return List.of();
        final int count = mModel.getCount();
        StripLayoutTab[] tabs = new StripLayoutTab[count];

        for (int i = 0; i < count; i++) {
            final Tab tab = assumeNonNull(mModel.getTabAt(i));
            final int id = tab.getId();
            final StripLayoutTab oldTab = findTabById(id);
            boolean isPinned = tab.getIsPinned();
            tabs[i] = oldTab != null ? oldTab : createStripTab(id, isPinned, tab.getAlertState());
            setAccessibilityDescription(tabs[i], tab);
        }

        mStripTabs = tabs;
        // Update stripViews since tabs are updated.
        rebuildStripViews();

        // If a tab close is animating, the resize may be handled elsewhere.
        if (mPendingMouseTabClosure) return null;
        recordPinnedOnlyTabStripUserAction();

        // Otherwise, animate the required width changes.
        computeIdealViewPositions();
        finishAnimationsAndCloseDyingTabs();
        return computeAndUpdateTabWidth(
                /* animate= */ true, /* deferAnimations= */ deferAnimations);
    }

    private String buildGroupAccessibilityDescription(StripLayoutGroupTitle groupTitle) {
        Resources res = mContext.getResources();

        // 1. Determine the correct base a11y string for the group depending on its shared state.
        @StringRes int resId = R.string.accessibility_tabstrip_group;
        if (groupTitle.isGroupShared()) {
            resId =
                    groupTitle.getNotificationBubbleShown()
                            ? R.string.accessibility_tabstrip_shared_group_with_new_activity
                            : R.string.accessibility_tabstrip_shared_group;
        }
        String groupDescription = res.getString(resId, groupTitle.getTitle());

        // 2. Retrieve the grouped tabs and get the tabs description.
        List<Tab> relatedTabs =
                mModel == null ? List.of() : mModel.getTabsInGroup(groupTitle.getTabGroupId());
        int relatedTabsCount = relatedTabs.size();
        String groupDetails;
        if (relatedTabsCount > 0) {
            String firstTitle = relatedTabs.get(0).getTitle();
            String tabsDescription =
                    relatedTabsCount == 1
                            ? firstTitle
                            : res.getString(
                                    R.string.accessibility_tabstrip_group_multiple_tabs,
                                    firstTitle,
                                    relatedTabsCount - 1);
            groupDetails =
                    res.getString(
                            R.string.accessibility_tabstrip_group_with_tabs,
                            groupDescription,
                            tabsDescription);
        } else {
            groupDetails = groupDescription;
        }

        // 3. Get the collapsed/expanded state.
        @StringRes
        int collapsedStateId =
                groupTitle.isCollapsed()
                        ? R.string.accessibility_tabstrip_group_collapsed
                        : R.string.accessibility_tabstrip_group_expanded;
        String collapsedState = res.getString(collapsedStateId);

        // 4. Return the final formatted string containing base details and the state.
        return res.getString(
                R.string.accessibility_tabstrip_group_with_state, groupDetails, collapsedState);
    }

    private void updateGroupAccessibilityDescription(@Nullable StripLayoutGroupTitle groupTitle) {
        if (groupTitle == null) return;
        groupTitle.setAccessibilityDescription(buildGroupAccessibilityDescription(groupTitle));
    }

    @Override
    public void releaseResourcesForGroupTitle(@Nullable TabGroupId groupId) {
        if (mLayerTitleCache != null) mLayerTitleCache.removeGroupTitle(groupId);
    }

    @Override
    public void rebuildResourcesForGroupTitle(StripLayoutGroupTitle groupTitle) {
        updateGroupTitleBitmapIfNeeded(groupTitle);
    }

    private AnimatorListener getCollapseAnimatorListener(
            @Nullable StripLayoutGroupTitle collapsedGroupTitle) {
        return new AnimatorListenerAdapter() {
            @Override
            public void onAnimationEnd(Animator animation) {
                if (collapsedGroupTitle != null) collapsedGroupTitle.setBottomIndicatorWidth(0.f);
            }
        };
    }

    void collapseTabGroupForTesting(StripLayoutGroupTitle groupTitle, boolean isCollapsed) {
        updateTabGroupCollapsed(groupTitle, isCollapsed, true);
        // End animator set to invoke all pending listeners on set.
        finishAnimations();
    }

    private @Nullable Animator updateTabCollapsed(
            @Nullable StripLayoutTab tab, boolean isCollapsed, boolean animate) {
        if (tab == null) return null;
        tab.setCollapsed(isCollapsed);

        // The tab expand will be handled when the tab strip resizes, since we'll need to first
        // update mCachedTabWidth.
        if (!isCollapsed) return null;

        // Set to the tab overlap width so the tab effectively takes up no space. If we instead
        // animate to 0, the following tabs will unexpectedly be shifted as this tab takes up
        // "negative" space.
        if (!animate) {
            tab.setWidth(TAB_OVERLAP_WIDTH_DP);
            return null;
        }

        return getViewWidthAnimator(tab, TAB_OVERLAP_WIDTH_DP, ANIM_TAB_RESIZE_MS);
    }

    private void updateTabGroupCollapsed(
            StripLayoutGroupTitle groupTitle, boolean isCollapsed, boolean animate) {
        if (mModel == null) return;
        if (groupTitle.isCollapsed() == isCollapsed) return;

        List<Animator> collapseAnimationList = animate ? new ArrayList<>() : null;

        finishAnimations();
        groupTitle.setCollapsed(isCollapsed);
        List<StripLayoutTab> groupedTabs =
                StripLayoutUtils.getGroupedTabs(mModel, mStripTabs, groupTitle.getTabGroupId());
        boolean hasDirtyTab = false;
        if (isCollapsed && !groupTitle.getNotificationBubbleShown()) {
            for (StripLayoutTab tab : groupedTabs) {
                if (tab.getNotificationBubbleShown()) {
                    hasDirtyTab = true;
                    break;
                }
            }
        }
        boolean updateNotificationBubble =
                hasDirtyTab || (!isCollapsed && groupTitle.getNotificationBubbleShown());
        if (updateNotificationBubble) {
            groupTitle.setNotificationBubbleShown(isCollapsed);
            updateGroupTextAndSharedState(groupTitle, /* resizeStrip= */ false);
        }
        if (!updateNotificationBubble || mLayerTitleCache == null) {
            updateGroupAccessibilityDescription(groupTitle);
        }
        for (StripLayoutTab tab : groupedTabs) {
            if (collapseAnimationList != null) {
                Animator animator = updateTabCollapsed(tab, isCollapsed, true);
                if (animator != null) collapseAnimationList.add(animator);
            } else {
                updateTabCollapsed(tab, isCollapsed, false);
            }
        }

        // Similar to bottom indicator collapse animation, the expansion animation should also begin
        // from the padded width of the group title.
        if (!isCollapsed) {
            groupTitle.setBottomIndicatorWidth(groupTitle.getPaddedWidth());
        }

        finishAnimationsAndCloseDyingTabs();
        List<Animator> resizeAnimationList =
                computeAndUpdateTabWidth(/* animate= */ animate, /* deferAnimations= */ animate);
        if (collapseAnimationList != null) {
            StripLayoutGroupTitle collapsedGroupTitle = null;
            if (isCollapsed) {
                // Animate bottom indicator down to the group title padded width when collapsing,
                // and then hide the remaining portion under the group title.
                collapsedGroupTitle = groupTitle;
                collapseAnimationList.add(
                        CompositorAnimator.ofFloatProperty(
                                mUpdateHost.getAnimationHandler(),
                                groupTitle,
                                StripLayoutGroupTitle.BOTTOM_INDICATOR_WIDTH,
                                groupTitle.getBottomIndicatorWidth(),
                                groupTitle.getPaddedWidth(),
                                ANIM_TAB_RESIZE_MS));
            }

            if (resizeAnimationList != null) collapseAnimationList.addAll(resizeAnimationList);
            startAnimations(
                    collapseAnimationList, getCollapseAnimatorListener(collapsedGroupTitle));
        } else {
            if (isCollapsed) {
                groupTitle.setBottomIndicatorWidth(0.f);
            }
            updateScrollOffsetLimits();
            computeIdealViewPositions();
        }

        // Select an adjacent expanded tab if the current active tab is being collapsed, If all
        // tabs are collapsed, open a ntp.
        if (isCollapsed && mModel != null) {
            Tab activeTab = getTabById(getActiveTabId());
            if (activeTab != null && groupTitle.getTabGroupId().equals(activeTab.getTabGroupId())) {
                List<Tab> excludedTabs = mModel.getTabsInGroup(activeTab.getTabGroupId());
                Tab nextTab =
                        NextTabSelectionUtil.findNearbyNotClosingTab(
                                mModel, mModel.indexOf(activeTab), excludedTabs);

                boolean tabSelected = false;
                if (nextTab != null) {
                    TabGroupId nextGroupId = nextTab.getTabGroupId();
                    if (nextGroupId == null || !mModel.getTabGroupCollapsed(nextGroupId)) {
                        TabModelUtils.setIndex(mModel, mModel.indexOf(nextTab));
                        tabSelected = true;
                    }
                }

                if (!tabSelected && mTabCreator != null) {
                    TabCreatorUtil.launchNtp(mTabCreator);
                }
            }
        }
    }

    /**
     * Handles edge cases such as merging an active tab into a collapsed tab group through GTS,
     * followed by exiting GTS with a back gesture. The tab group containing the active tab should
     * be expanded.
     */
    protected void expandGroupOnGtsExit() {
        if (mModel == null) return;
        StripLayoutTab activeTab = getActiveStripTab();
        if (activeTab == null) {
            return;
        }
        Tab tab = getTabById(activeTab.getTabId());
        TabGroupId tabGroupId = tab != null ? tab.getTabGroupId() : null;
        if (tabGroupId != null && mModel.getTabGroupCollapsed(tabGroupId)) {
            mModel.setTabGroupCollapsed(tabGroupId, /* isCollapsed= */ false);
            bringActiveTabToVisibleArea(LayoutManagerImpl.time(), /* animate= */ true);
        }
    }

    @Override
    public int getNextIndexAfterClose(Collection<StripLayoutTab> closingStripTabs) {
        if (mModel == null || closingStripTabs == null || closingStripTabs.isEmpty()) {
            return TabModel.INVALID_TAB_INDEX;
        }

        List<Tab> closingTabs = new ArrayList<>(closingStripTabs.size());
        for (StripLayoutTab stripTab : closingStripTabs) {
            Tab tab = getTabById(stripTab.getTabId());
            if (tab != null) {
                closingTabs.add(tab);
            }
        }
        if (closingTabs.isEmpty()) {
            return TabModel.INVALID_TAB_INDEX;
        }

        Tab nextTab =
                NextTabSelectionUtil.getNextTabIfClosed(
                        mModel, /* modelDelegate= */ null, closingTabs, /* uponExit= */ false);
        return nextTab != null ? mModel.indexOf(nextTab) : TabModel.INVALID_TAB_INDEX;
    }

    /**
     * Called when a tab has been merged into or removed from a group. Rebuilds the views and
     * re-computes ideal positions, since the order may have changed.
     */
    private void onTabMergeToOrMoveOutOfGroup() {
        finishAnimations();
        // Moving a tab into/out-of a group may cause the orders of views (i.e. the group indicator)
        // to change. The bottom indicator width may also change. Rebuild views to address this. We
        // need to rebuild tabs as well, since we get this signal before we get the #didMoveTab
        // event, meaning mStripViews is still stale.
        rebuildStripTabs(/* deferAnimations= */ false);
        // Since views may have swapped, re-calculate ideal positions here.
        computeIdealViewPositions();
    }

    /**
     * Called to refresh the group title bitmap when it may have changed (text, color, or shared
     * group avatar).
     *
     * @param groupTitle The group title to refresh the bitmap for.
     */
    private void updateGroupTitleBitmapIfNeeded(StripLayoutGroupTitle groupTitle) {
        if (mLayerTitleCache == null) return;
        if (groupTitle.isVisible()) {
            mLayerTitleCache.getUpdatedGroupTitle(
                    groupTitle.getTabGroupId(), groupTitle.getTitle(), mIncognito);
            mRenderHost.requestRender();
        }
    }

    private void updateGroupTitleTint(StripLayoutGroupTitle groupTitle) {
        if (mModel == null) return;
        int colorId = mModel.getTabGroupColor(groupTitle.getTabGroupId());
        // If the color is invalid, temporarily assign a default placeholder color.
        if (colorId == TabGroupColorUtils.INVALID_COLOR_ID) colorId = TabGroupColorId.GREY;
        updateGroupTitleTint(groupTitle, colorId);
    }

    private void updateGroupTitleTint(
            @Nullable StripLayoutGroupTitle groupTitle, @TabGroupColorId int newColor) {
        if (groupTitle == null) return;

        groupTitle.updateTint(newColor);
        updateGroupTitleBitmapIfNeeded(groupTitle);
    }

    @VisibleForTesting
    void updateGroupTextAndSharedState(@Nullable TabGroupId tabGroupId) {
        updateGroupTextAndSharedState(findGroupTitle(tabGroupId), /* resizeStrip= */ true);
    }

    private void updateGroupTextAndSharedState(
            @Nullable StripLayoutGroupTitle groupTitle, boolean resizeStrip) {
        if (groupTitle == null
                || mModel == null
                || !mModel.containsTabGroup(groupTitle.getTabGroupId())) {
            return;
        }
        updateGroupTextAndSharedStateUnchecked(groupTitle, resizeStrip);
    }

    /**
     * Sets a non-empty title text for the given group indicator. Also updates the title text
     * bitmap, accessibility description, and tab/indicator sizes if necessary. If the group is
     * shared, it may also update user avatars and the notification bubble. This method does not
     * check if the group exists as during initialization it may not yet exist, but should be drawn.
     *
     * @param groupTitle The {@link StripLayoutGroupTitle} that we're update the title text for.
     * @param resizeStrip Whether to recompute tab widths or request an update if the group title's
     *     width changed.
     */
    private void updateGroupTextAndSharedStateUnchecked(
            StripLayoutGroupTitle groupTitle, boolean resizeStrip) {
        if (mLayerTitleCache == null || mModel == null) return;

        // Ignore updates for closing group indicators. This prevents assertion errors from using
        // stale group properties.
        if (groupTitle.willClose()) return;

        // 1. Update indicator text and width.
        String titleText =
                TabGroupTitleUtils.getDisplayableTitle(
                        mContext, mModel, groupTitle.getTabGroupId());
        int widthPx = mLayerTitleCache.getTitleWidth(mIncognito, titleText);
        float widthDp = widthPx / mContext.getResources().getDisplayMetrics().density;
        float oldWidth = groupTitle.getWidth();

        // Recalculate width, including avatar width for shared groups if applicable.
        groupTitle.updateTitle(titleText, widthDp);
        updateGroupAccessibilityDescription(groupTitle);

        // 2. Update title text and avatar bitmap if needed.
        updateGroupTitleBitmapIfNeeded(groupTitle);

        // 3. Handle indicator size change if needed.
        if (resizeStrip && groupTitle.getWidth() != oldWidth) {
            if (groupTitle.isVisible()) {
                // If on-screen, this may result in the ideal tab width changing.
                finishAnimationsAndCloseDyingTabs();
                computeAndUpdateTabWidth(/* animate= */ false, /* deferAnimations= */ false);
            } else {
                // If off-screen, request an update so we re-calculate tab initial positions and the
                // scroll offset limit.
                mUpdateHost.requestUpdate();
            }
        }
    }

    @VisibleForTesting
    @Contract("!null -> !null")
    public @Nullable StripLayoutGroupTitle findGroupTitle(@Nullable TabGroupId tabGroupId) {
        return StripLayoutUtils.findGroupTitle(mStripGroupTitles, tabGroupId);
    }

    private StripLayoutGroupTitle findOrCreateGroupTitle(TabGroupId tabGroupId) {
        StripLayoutGroupTitle groupTitle = findGroupTitle(tabGroupId);
        if (groupTitle != null && groupTitle.isDying()) {
            groupTitle = null;
        }
        return groupTitle == null ? createGroupTitle(tabGroupId) : groupTitle;
    }

    private StripLayoutGroupTitle createGroupTitle(TabGroupId tabGroupId) {
        // Delay setting the collapsed state, since mStripViews may not yet be up to date.
        StripLayoutGroupTitle groupTitle =
                new StripLayoutGroupTitle(
                        mContext,
                        /* delegate= */ this,
                        /* clickHandler= */ this,
                        /* longClickHandler= */ this,
                        /* keyboardFocusHandler= */ this,
                        /* accessibilityFocusHandler= */ this,
                        mIncognito,
                        tabGroupId);
        pushPropertiesToGroupTitle(groupTitle);

        // Must pass in the group title instead of group id, since the StripLayoutGroupTitle has not
        // been added to mStripViews yet.
        updateGroupTitleTint(groupTitle);
        updateGroupTextAndSharedState(groupTitle, /* resizeStrip= */ true);

        // Update tab group share avatars if necessary. The data sharing observer should already be
        // in place by this point.
        updateSharedTabGroupIfNeeded(groupTitle);
        return groupTitle;
    }

    private void pushPropertiesToGroupTitle(StripLayoutGroupTitle groupTitle) {
        groupTitle.setDrawY(0);
        groupTitle.setHeight(mHeight);
        groupTitle.setTouchTargetInsets(null, mTopPadding, null, -mTopPadding);
    }

    @VisibleForTesting
    void rebuildStripViews() {
        if (mModel != null && mTabStateInitialized) {
            copyTabsWithGroupTitles();
            buildBottomIndicator();
            showNotificationBubblesForSharedTabGroups();
        } else {
            copyTabs();
        }
        // If views are reordered, the CompositorView's keyboard focus index will be wrong; fix it.
        mUpdateHost.requestUpdate(
                () -> {
                    @Nullable StripLayoutView keyboardFocusedView = getKeyboardFocusedView();
                    if (keyboardFocusedView != null) {
                        mManagerHost.requestKeyboardFocus(mSceneOverlay, keyboardFocusedView);
                    }
                });
    }

    private void rebuildStripViewsAfterMove() {
        if (mReorderDelegate.isReorderingTab()) {
            // Update strip start and end margins to create more space for first tab or last tab
            // to drag out of group.
            mReorderDelegate.setEdgeMarginsForReorder(mStripTabs);
        }
        // When tab groups are moved, each tab is moved one-by-one. During this process, the
        // invariant that tab groups must be contiguous is temporarily broken, so we suppress
        // rebuilding until the entire group is moved. See https://crbug.com/329318567.
        // TODO(crbug.com/329335086): Investigate reordering (with #moveElement) instead of
        // rebuilding here.
        rebuildStripViews();
        computeIdealViewPositions();
    }

    /**
     * Returns the tab group count. Should only be called when rebuilding the tab strip, as we've
     * previously seen {@link TabModel#getTabGroupCount()} be incorrect on startup. That said, other
     * call-sites should use the aforementioned TabModel method if possible.
     * TODO(crbug.com/454960178): Investigate if this is still needed.
     */
    private int getTabGroupCount() {
        if (mModel == null) return 0;

        Set<TabGroupId> groupIds = new HashSet<>();

        for (int i = 0; i < mStripTabs.length; ++i) {
            final StripLayoutTab stripTab = mStripTabs[i];
            final Tab tab = mModel.getTabByIdChecked(stripTab.getTabId());
            if (mModel.isTabInTabGroup(tab)) {
                TabGroupId groupId = tab.getTabGroupId();
                if (groupId != null) {
                    groupIds.add(groupId);
                }
            }
        }

        TabGroupId tabGroupIdToHide = mGroupIdToHideSupplier.get();
        if (tabGroupIdToHide != null && !groupIds.contains(tabGroupIdToHide)) {
            // Rebuilding tab strip with a group ID to hide without a matching Tab.
            // TODO(crbug.com/443337907): When we migrate the close button flow to the new closure
            //  flow, we should be able to assert that this should be unreachable, rather than just
            //  clearing the invalid state. This is currently possible because of the sequence of
            //  events we get when confirming a group deletion: we rebuild on the tab closure event,
            //  but clear the state on the group removal event.
            mGroupIdToHideSupplier.set(null);
        }

        return groupIds.size();
    }

    private void buildBottomIndicator() {
        if (mStripTabs.length == 0 || mTabResizeAnimRunning || mModel == null) {
            return;
        }
        for (int i = 0; i < mStripGroupTitles.length; i++) {
            StripLayoutGroupTitle groupTitle = mStripGroupTitles[i];
            if (groupTitle == null
                    || groupTitle.isCollapsed()
                    || groupTitle.getTabGroupId().equals(mGroupIdToHideSupplier.get())) {
                continue;
            }

            // Calculate the bottom indicator width.
            float bottomIndicatorWidth =
                    StripLayoutUtils.calculateBottomIndicatorWidth(
                            groupTitle, mModel, mStripTabs, getUnpinnedTabWidth());

            // Update the bottom indicator width.
            if (groupTitle.getBottomIndicatorWidth() != bottomIndicatorWidth) {
                groupTitle.setBottomIndicatorWidth(bottomIndicatorWidth);
            }
        }
    }

    private void copyTabsWithGroupTitles() {
        if (mModel == null) return;
        if (mStripTabs.length == 0) {
            for (StripLayoutGroupTitle groupTitle : mStripGroupTitles) {
                groupTitle.setTabBubbler(null);
            }
            mStripGroupTitles = new StripLayoutGroupTitle[0];
            mStripViews = new StripLayoutView[0];
            return;
        }

        int numGroups = getTabGroupCount();

        // If we have tab group to hide due to running tab group delete dialog, then skip the tab
        // group when rebuilding StripViews.
        if (mGroupIdToHideSupplier.get() != null) {
            if (mModel.containsTabGroup(mGroupIdToHideSupplier.get())) {
                if (numGroups > 0) numGroups--;
            } else {
                assert false : "Rebuilding tab strip with a nonexistent group ID to hide.";
                mGroupIdToHideSupplier.set(null);
            }
        }

        int groupTitleIndex = 0;
        StripLayoutGroupTitle[] groupTitles = new StripLayoutGroupTitle[numGroups];
        Set<TabGroupId> seenGroupIds = new HashSet<>();

        int numViews = mStripTabs.length + numGroups;
        if (numViews != mStripViews.length) {
            mStripViews = new StripLayoutView[numViews];
        }

        int viewIndex = 0;
        // First view will be tab group title if first tab is grouped.
        Tab firstTab = assumeNonNull(getTabById(mStripTabs[0].getTabId()));
        if (mModel.isTabInTabGroup(firstTab)) {
            TabGroupId tabGroupId = firstTab.getTabGroupId();
            assert tabGroupId != null;
            seenGroupIds.add(tabGroupId);
            if (!tabGroupId.equals(mGroupIdToHideSupplier.get())) {
                StripLayoutGroupTitle groupTitle = findOrCreateGroupTitle(tabGroupId);
                if (TabUiUtils.shouldShowIphForSync(mTabGroupSyncService, tabGroupId.getToken())) {
                    mLastSyncedGroupIdForIph = tabGroupId;
                }
                groupTitles[groupTitleIndex++] = groupTitle;
                mStripViews[viewIndex++] = groupTitle;
            }
        }
        // Copy the StripLayoutTabs and create group titles where needed.
        for (int i = 0; i < mStripTabs.length - 1; i++) {
            final StripLayoutTab stripTab = mStripTabs[i];
            mStripViews[viewIndex++] = stripTab;

            Tab currTab = assumeNonNull(getTabById(stripTab.getTabId()));
            Tab nextTab = assumeNonNull(getTabById(mStripTabs[i + 1].getTabId()));
            TabGroupId nextTabGroupId = nextTab.getTabGroupId();
            boolean nextTabInGroup = mModel.isTabInTabGroup(nextTab);
            boolean areRelatedTabs =
                    nextTabInGroup
                            ? assumeNonNull(nextTabGroupId).equals(currTab.getTabGroupId())
                            : false;
            if (nextTabInGroup && !areRelatedTabs) {
                assumeNonNull(nextTabGroupId);
                if (seenGroupIds.contains(nextTabGroupId)) {
                    assert false : "Rebuilding tab strip with a non-contiguous tab group.";
                    continue;
                }
                seenGroupIds.add(nextTabGroupId);
                if (!nextTabGroupId.equals(mGroupIdToHideSupplier.get())) {
                    StripLayoutGroupTitle groupTitle = findOrCreateGroupTitle(nextTabGroupId);
                    if (TabUiUtils.shouldShowIphForSync(
                            mTabGroupSyncService, nextTabGroupId.getToken())) {
                        mLastSyncedGroupIdForIph = nextTabGroupId;
                    }
                    groupTitles[groupTitleIndex++] = groupTitle;
                    mStripViews[viewIndex++] = groupTitle;
                }
            }
        }
        // Final view will be the last tab.
        assert viewIndex == mStripViews.length - 1 : "Did not find all tab groups.";
        mStripViews[viewIndex] = mStripTabs[mStripTabs.length - 1];

        // Destroy TabBubbler for removed group titles.
        List<StripLayoutGroupTitle> newGroupTitles = new ArrayList<>(Arrays.asList(groupTitles));
        for (StripLayoutGroupTitle groupTitle : mStripGroupTitles) {
            if (!newGroupTitles.contains(groupTitle)) {
                groupTitle.setTabBubbler(null);
            }
        }

        int oldGroupCount = mStripGroupTitles.length;
        mStripGroupTitles = groupTitles;
        if (mStripGroupTitles.length != oldGroupCount) {
            for (int i = 0; i < mStripGroupTitles.length; ++i) {
                final StripLayoutGroupTitle groupTitle = mStripGroupTitles[i];
                boolean isCollapsed = mModel.getTabGroupCollapsed(groupTitle.getTabGroupId());
                updateTabGroupCollapsed(groupTitle, isCollapsed, false);
            }
            finishAnimationsAndCloseDyingTabs();
            computeAndUpdateTabWidth(/* animate= */ true, /* deferAnimations= */ false);
        }
    }

    private void copyTabs() {
        int numViews = mStripTabs.length;
        if (numViews != mStripViews.length) {
            mStripViews = new StripLayoutView[numViews];
        }
        for (int i = 0; i < mStripViews.length; i++) {
            mStripViews[i] = mStripTabs[i];
        }
    }

    @Override
    public void refresh() {
        mUpdateHost.requestUpdate();
    }

    @Override
    public void resizeTabStrip(@Nullable StripLayoutTab tabToAnimate, boolean tabAddedAnimation) {
        finishAnimationsAndCloseDyingTabs();
        if (tabToAnimate != null) {
            if (!tabAddedAnimation) {
                // Resize the tab strip accordingly.
                resizeStripOnTabClose();
            } else {
                List<Animator> animationList =
                        computeAndUpdateTabWidth(/* animate= */ true, /* deferAnimations= */ true);
                if (animationList != null) {
                    runTabAddedAnimator(animationList, tabToAnimate);
                }
            }
        } else {
            computeAndUpdateTabWidth(/* animate= */ false, /* deferAnimations= */ false);
        }

        // Update the ideal view positions, since these are needed for reorder offset calculations.
        computeIdealViewPositions();
    }

    private StripLayoutTab createPlaceholderStripTab() {
        StripLayoutTab tab =
                new StripLayoutTab(
                        mContext,
                        Tab.INVALID_TAB_ID,
                        /* clickHandler= */ this,
                        /* longClickHandler= */ this,
                        /* keyboardFocusHandler= */ this,
                        /* accessibilityFocusHandler= */ this,
                        mTabLoadTrackerHost,
                        mUpdateHost,
                        mIncognito,
                        /* isPinned= */ false,
                        /* alertState= */ TabAlert.NONE);
        mTabDelegate.setIsTabPlaceholder(tab, true);

        // TODO(crbug.com/40942588): Added placeholder a11y descriptions to prevent crash due
        //  to invalid a11y node. Replace with official strings when available.
        String description = "Placeholder Tab";
        String title = "Placeholder";
        tab.setAccessibilityDescription(description, title, Resources.ID_NULL);

        pushPropertiesToTab(tab);

        return tab;
    }

    @VisibleForTesting
    StripLayoutTab createStripTab(int id, boolean isPinned, @TabAlert int alertState) {
        // TODO: Cache these
        StripLayoutTab tab =
                new StripLayoutTab(
                        mContext,
                        id,
                        /* clickHandler= */ this,
                        /* longClickHandler= */ this,
                        /* keyboardFocusHandler= */ this,
                        /* accessibilityFocusHandler= */ this,
                        mTabLoadTrackerHost,
                        mUpdateHost,
                        mIncognito,
                        isPinned,
                        alertState);

        if (isActiveTab(id)) {
            StripLayoutTabDelegate.setTabVisibility(tab, /* isVisible= */ true);
        }

        Tab modelTab = getTabById(id);
        if (modelTab != null) {
            syncSplitTabPosition(tab, modelTab);
        }

        pushPropertiesToTab(tab);

        return tab;
    }

    private void pushPropertiesToPlaceholder(StripLayoutTab placeholderTab, @Nullable Tab tab) {
        if (tab == null) return;
        placeholderTab.setTabId(tab.getId());
        placeholderTab.setAlertState(tab.getAlertState());
        syncSplitTabPosition(placeholderTab, tab);
        mTabDelegate.setIsTabPlaceholder(placeholderTab, false);
        setAccessibilityDescription(placeholderTab, tab);
    }

    private void pushPropertiesToTab(StripLayoutTab tab) {
        // The close button is visible by default except for pinned tabs. If it should be hidden on
        // tab creation, do not animate the fade-out. See (https://crbug.com/40231105).
        float targetWidth = StripLayoutUtils.getTabWidth(tab, getUnpinnedTabWidth());
        boolean shouldShowCloseButton =
                !tab.getIsPinned()
                        && targetWidth >= StripLayoutTabDelegate.getCloseButtonWidthThreshold(tab);
        tab.setCanShowCloseButton(shouldShowCloseButton, false);

        // This is an effective width of 0 due to how we overlap tabs.
        tab.setWidth(TAB_OVERLAP_WIDTH_DP);
        tab.setHeight(mHeight);
        tab.setTouchTargetInsets(null, mTopPadding, null, -mTopPadding);
    }

    /**
     * @param id The Tab id.
     * @return The StripLayoutTab that corresponds to that tabid.
     */
    @VisibleForTesting
    public @Nullable StripLayoutTab findTabById(int id) {
        return StripLayoutUtils.findTabById(mStripTabs, id);
    }

    /** Set the underline state for a tab. */
    private void setTabUnderline(int tabId, boolean isUnderlined) {
        StripLayoutTab stripTab = findTabById(tabId);
        if (stripTab != null) {
            stripTab.setIsUnderlined(isUnderlined);
        }
    }

    /** Reset the underline animation cycle for a tab. */
    private void resetTabUnderlineAnimationCycle(int tabId) {
        StripLayoutTab stripTab = findTabById(tabId);
        if (stripTab != null) {
            stripTab.resetUnderlineAnimationCycle();
        }
    }

    private int findIndexForTab(int id) {
        return StripLayoutUtils.findIndexForTab(mStripTabs, id);
    }

    private boolean isEndMostTab(int tabId) {
        return mStripTabs.length > 0 && tabId == mStripTabs[mStripTabs.length - 1].getTabId();
    }

    private boolean isLiveTab(StripLayoutTab tab) {
        return !tab.isDraggedOffStrip() && !tab.isCollapsed() && !tab.isDying();
    }

    /** Returns the total number of pinned tabs that are live. */
    private int getNumLivePinnedTabs() {
        int numPinnedTabs = 0;

        for (StripLayoutTab tab : mStripTabs) {
            if (!tab.getIsPinned()) break;
            if (isLiveTab(tab)) numPinnedTabs++;
        }

        return numPinnedTabs;
    }

    /**
     * Calculates the strip width such that it aligns with the end-most (closing) tab's far edge.
     * This is so that the next tab's far edge will (at most) slide to this position. This will
     * guarantee that either a) the next tab's close button will slide to where the cursor clicked
     * or b) the tabs will expand to their max width, but won't reach the cursor. Should only be
     * called from {@link #getStripWidthForResizing}.
     *
     * @param closingEndMostTabDrawX The drawX of the end-most (closing) {@link StripLayoutTab}.
     * @param closingEndMostTabWidth The width of the end-most (closing) {@link StripLayoutTab}.
     * @return The target available width, such that the next tab's close button will align with the
     *     cursor, as it just clicked to close the end-most tab.
     */
    private float getStripWidthForEndMostTabMouseClosure(
            float closingEndMostTabDrawX, float closingEndMostTabWidth) {
        if (LocalizationUtils.isLayoutRtl()) {
            return mWidth - mRightMargin - closingEndMostTabDrawX;
        } else {
            return closingEndMostTabDrawX + closingEndMostTabWidth - mLeftMargin;
        }
    }

    /**
     * Returns the width of the tab strip when resizing the strip. Accounts for the restricted
     * resizing when closing tabs with the mouse. Should only be called from {@link
     * #getAvailableTabWidthForResizing}.
     */
    private float getStripWidthForResizing() {
        // If we're resizing in response to a mouse click closing the end-most tab, we may restrict
        // the resize to align the next tab's close button with the cursor.
        if (mClosingEndMostTabDrawX != null && mClosingEndMostTabWidth != null) {
            return getStripWidthForEndMostTabMouseClosure(
                    mClosingEndMostTabDrawX, mClosingEndMostTabWidth);
        }

        // Otherwise, the entirety of the tab strip width is available.
        return mWidth - mLeftMargin - mRightMargin;
    }

    /**
     * Returns the available width for tabs when resizing the strip. Accounts for both tab group
     * indicators and restricted resizing when closing tabs with the mouse.
     */
    private float getAvailableTabWidthForResizing() {
        // TODO(crbug.com/419015257): Move to separate file/delegate and add tests.
        float stripWidth = getStripWidthForResizing();
        for (int i = 0; i < mStripGroupTitles.length; i++) {
            final StripLayoutGroupTitle groupTitle = mStripGroupTitles[i];
            if (groupTitle.isDying()) continue;
            stripWidth -= (groupTitle.getWidth() - mGroupTitleOverlapWidth);
        }
        return stripWidth - getTotalPinnedTabsWidth();
    }

    private void computeCachedTabWidth() {
        // 1. Compute the number of live unpinned standalone tabs and Split Views. Each Split View
        // occupies 1 normal tab slot at preferred width, while enforcing 2x minimum width when the
        // strip is compressed.
        int standaloneCount = 0;
        int splitPairCount = 0;
        for (int i = 0; i < mStripTabs.length; i++) {
            final StripLayoutTab tab = mStripTabs[i];
            if (tab.getIsPinned() || !isLiveTab(tab)) continue;
            if (i + 1 < mStripTabs.length
                    && StripLayoutUtils.areTabsInSameSplit(tab, mStripTabs[i + 1])
                    && !mStripTabs[i + 1].getIsPinned()
                    && isLiveTab(mStripTabs[i + 1])) {
                splitPairCount++;
                i++;
            } else {
                standaloneCount++;
            }
        }
        int numTabUnits = Math.max(standaloneCount + splitPairCount, 1);
        float stripWidth = getAvailableTabWidthForResizing();
        float minTabWidth = StripLayoutUtils.getMinTabWidthDp();

        // 2. Compute additional width we gain from overlapping the tab units.
        float overlapWidth = TAB_OVERLAP_WIDTH_DP * (numTabUnits - 1);

        // 3. Calculate the optimal tab width.
        float optimalTabWidth = (stripWidth + overlapWidth) / numTabUnits;

        // If Split Views clamp at their 2x minimum width (2 * minTabWidth - overlap), deduct their
        // clamped effective width so standalone tabs use the exact remaining space.
        float minSplitWidth = 2f * minTabWidth - TAB_OVERLAP_WIDTH_DP;
        if (splitPairCount > 0 && standaloneCount > 0 && optimalTabWidth < minSplitWidth) {
            float splitEffectiveWidth = splitPairCount * 2f * (minTabWidth - TAB_OVERLAP_WIDTH_DP);
            float remainingEffectiveWidth =
                    (stripWidth - TAB_OVERLAP_WIDTH_DP) - splitEffectiveWidth;
            optimalTabWidth = TAB_OVERLAP_WIDTH_DP + (remainingEffectiveWidth / standaloneCount);
        }

        // 4. Calculate the realistic tab width.
        mCachedTabWidthSupplier.set(
                MathUtils.clamp(optimalTabWidth, minTabWidth, MAX_TAB_WIDTH_DP));
    }

    /**
     * Computes and updates the tab width when resizing the tab strip.
     *
     * @param animate Whether to animate the update.
     * @param deferAnimations Whether to defer animations.
     * @return A list of animators for the tab width update.
     */
    private @Nullable List<Animator> computeAndUpdateTabWidth(
            boolean animate, boolean deferAnimations) {
        // Skip updating the tab width when the tab strip width is unavailable.
        if (mWidth == 0) {
            return null;
        }

        // Suppress resizes from tab closures from mouse. We may still need to animate the closing
        // tab shrinking, though. If closing the end-most tab, we may need to partially resize to
        // align the next tab's close button with the cursor (if possible).
        boolean delayingResizeForMouseClose =
                mPendingMouseTabClosure
                        && mClosingEndMostTabDrawX == null
                        && mClosingEndMostTabWidth == null;

        // 1. Recompute cached tab width.
        if (!delayingResizeForMouseClose) {
            computeCachedTabWidth();
        }

        // 2. Prepare animations and propagate width to all tabs.
        ArrayList<Animator> resizeAnimationList = null;
        if (animate) resizeAnimationList = new ArrayList<>();
        for (int i = 0; i < mStripTabs.length; i++) {
            StripLayoutTab tab = mStripTabs[i];
            if (tab.isCollapsed()) continue;

            float targetTabWidth = StripLayoutUtils.getTabWidth(tab, getUnpinnedTabWidth());
            if (resizeAnimationList != null) {
                // Handle animating a tab being closed for TabletTabStripAnimation.
                if (tab.isDying()) {
                    resizeAnimationList.add(
                            getViewWidthAnimator(tab, TAB_OVERLAP_WIDTH_DP, ANIM_TAB_RESIZE_MS));
                    continue;
                }

                if (targetTabWidth > 0f && tab.getWidth() == targetTabWidth) {
                    // No need to create an animator to animate to the width we're already at.
                    continue;
                }

                resizeAnimationList.add(
                        getViewWidthAnimator(tab, targetTabWidth, ANIM_TAB_RESIZE_MS));
            } else {
                mStripTabs[i].setWidth(targetTabWidth);
            }
        }

        // Return early if there is no animation to run.
        if (resizeAnimationList == null) {
            buildBottomIndicator();
            mUpdateHost.requestUpdate();
            return null;
        }

        // 3. Animate bottom indicator when tab width change.
        for (int i = 0; i < mStripGroupTitles.length; i++) {
            StripLayoutGroupTitle groupTitle = mStripGroupTitles[i];
            if (groupTitle == null) {
                continue;
            }
            if (groupTitle.isCollapsed()) {
                continue;
            }
            float bottomIndicatorStartWidth = groupTitle.getBottomIndicatorWidth();
            float bottomIndicatorEndWidth =
                    StripLayoutUtils.calculateBottomIndicatorWidth(
                            groupTitle, assumeNonNull(mModel), mStripTabs, getUnpinnedTabWidth());

            if (bottomIndicatorEndWidth > 0f
                    && bottomIndicatorStartWidth == bottomIndicatorEndWidth) {
                // No need to create an animator to animate to the width we're already at.
                continue;
            }

            resizeAnimationList.add(
                    CompositorAnimator.ofFloatProperty(
                            mUpdateHost.getAnimationHandler(),
                            groupTitle,
                            StripLayoutGroupTitle.BOTTOM_INDICATOR_WIDTH,
                            bottomIndicatorStartWidth,
                            bottomIndicatorEndWidth,
                            ANIM_TAB_RESIZE_MS));
        }

        if (deferAnimations) return resizeAnimationList;
        startAnimations(resizeAnimationList, getTabResizeAnimatorListener());

        return null;
    }

    private AnimatorListener getTabResizeAnimatorListener() {
        return new AnimatorListenerAdapter() {
            @Override
            public void onAnimationStart(Animator animation) {
                mTabResizeAnimRunning = true;
            }

            @Override
            public void onAnimationEnd(Animator animation) {
                mTabResizeAnimRunning = false;
            }
        };
    }

    private void updateStrip() {
        // 1. Update the scroll offset limits
        updateScrollOffsetLimits();

        // 2. Calculate the ideal view positions
        computeIdealViewPositions();

        // 3. Calculate view stacking - update view draw properties and visibility.
        mStripStacker.pushDrawPropertiesToViews(
                mStripViews, getVisibleLeftBound(), getVisibleRightBound());
        mStripStacker.pushDrawPropertiesToButtons(
                mNewTabButton,
                mStripTabs,
                mLeftMargin,
                mRightMargin,
                mWidth,
                mNewTabButtonWidth,
                isTabStripFull());

        // 4. Create render list.
        createRenderList();

        // 5. Invalidate the accessibility provider in case the visible virtual views have changed.
        mRenderHost.invalidateAccessibilityProvider();

        // 6. Hide close buttons if tab width gets lower than 156dp.
        updateCloseButtons();

        // 7. Show dividers between inactive tabs.
        updateTabContainersAndDividers();

        // 8. Update the touchable rect.
        updateTouchableRect();
    }

    private float getStartPositionForStripViews() {
        // Shift all of the strip views over by the the left margin because we're no longer base
        // lined at 0.
        if (!LocalizationUtils.isLayoutRtl()) {
            return mLeftMargin + mScrollDelegate.getReorderStartMargin();
        } else {
            return mWidth
                    - TAB_OVERLAP_WIDTH_DP
                    - mRightMargin
                    - mScrollDelegate.getReorderStartMargin();
        }
    }

    private void computeIdealViewPositions() {
        float startX = getStartPositionForStripViews();
        boolean scrollOffsetAdded = false;
        boolean rtl = LocalizationUtils.isLayoutRtl();
        for (int i = 0; i < mStripViews.length; i++) {
            final StripLayoutView view = mStripViews[i];

            if (!scrollOffsetAdded
                    && (!(view instanceof StripLayoutTab)
                            || !((StripLayoutTab) view).getIsPinned())) {
                startX += MathUtils.flipSignIf(mScrollDelegate.getScrollOffset(), rtl);
                scrollOffsetAdded = true;
            }

            float delta;
            if (view instanceof StripLayoutTab tab) {
                // idealX represents where a tab should be placed in the tab strip.
                setTabIdealX(tab, startX);

                delta = (tab.getWidth() - TAB_OVERLAP_WIDTH_DP) * tab.getWidthWeight();
            } else if (view instanceof StripLayoutGroupTitle groupTitle) {
                // Offset to "undo" the tab overlap width as that doesn't apply to non-tab views.
                // Also applies the desired overlap with the previous tab.
                float drawXOffset = MathUtils.flipSignIf(mGroupTitleDrawXOffset, rtl);
                setGroupTitleIdealX(groupTitle, startX + drawXOffset);

                float overlapWidth = mGroupTitleOverlapWidth;
                if (groupTitle.isCollapsed()) {
                    // When a tab group is collapsed, both its left and right neighbors are tabs
                    // outside the group, so both sides should use the start margin instead of the
                    // end margin. We adjust the overlap width on the right to match the left side
                    // spacing.
                    overlapWidth -= StripLayoutGroupTitle.COLLAPSED_MARGIN_ADJUSTMENT_DP;
                }
                delta = (view.getWidth() - overlapWidth) * view.getWidthWeight();
            } else {
                assert false : "Unexpected view type in tab strip views.";
                delta = 0;
            }
            // Trailing margins will only be nonzero during reorder mode.
            delta += view.getTrailingMargin();
            delta = MathUtils.flipSignIf(delta, rtl);
            startX += delta;
        }
    }

    /**
     * Sets the idealX for the given {@link StripLayoutTab}. For LTR, this is the same as the
     * startX. For RTL, however, draw coordinates are still always anchored at the top-left of the
     * screen. This means we need to set the idealX to the left-side of the tab. This is the startX
     * minus the effective width of the tab.
     *
     * @param stripTab The {@link StripLayoutTab} to set the idealX for.
     * @param startX The idealX of the tab's starting side. This is the left side in LTR and the
     *     right side in RTL.
     */
    private void setTabIdealX(StripLayoutTab stripTab, float startX) {
        if (LocalizationUtils.isLayoutRtl()) {
            stripTab.setIdealX(startX - (stripTab.getWidth() - TAB_OVERLAP_WIDTH_DP));
        } else {
            stripTab.setIdealX(startX);
        }
    }

    /** See {@link #setTabIdealX}. Same concept, but for group titles. */
    private void setGroupTitleIdealX(StripLayoutGroupTitle groupTitle, float startX) {
        if (LocalizationUtils.isLayoutRtl()) {
            // Use the tab overlap width here. The group title's true width accounts for how much it
            // overlaps previous tab (i.e. the tab overlap width). Note that this is different from
            // the visual size, which can be found through StripLayoutGroupTitle#getPaddedWidth.
            groupTitle.setIdealX(startX - (groupTitle.getWidth() - TAB_OVERLAP_WIDTH_DP));
        } else {
            groupTitle.setIdealX(startX);
        }
    }

    private boolean shouldRenderView(StripLayoutView view) {
        return view.isVisible() && !view.isDraggedOffStrip();
    }

    private int getVisibleViewCount(StripLayoutView[] views) {
        int renderCount = 0;
        for (int i = 0; i < views.length; ++i) {
            if (shouldRenderView(views[i])) renderCount++;
        }
        return renderCount;
    }

    private void populateVisibleViews(StripLayoutView[] allViews, StripLayoutView[] viewsToRender) {
        int renderIndex = 0;
        for (int i = 0; i < allViews.length; ++i) {
            final StripLayoutView view = allViews[i];
            if (shouldRenderView(view)) viewsToRender[renderIndex++] = view;
        }
    }

    private void createRenderList() {
        // 1. Figure out how many tabs will need to be rendered.
        int tabRenderCount = getVisibleViewCount(mStripTabs);
        int groupTitleRenderCount = getVisibleViewCount(mStripGroupTitles);

        // 2. Reallocate the render list if necessary.
        if (mStripTabsToRender.length != tabRenderCount) {
            mStripTabsToRender = new StripLayoutTab[tabRenderCount];
        }
        if (mStripGroupTitlesToRender.length != groupTitleRenderCount) {
            mStripGroupTitlesToRender = new StripLayoutGroupTitle[groupTitleRenderCount];
        }

        // 3. Populate it with the visible tabs.
        populateVisibleViews(mStripTabs, mStripTabsToRender);
        populateVisibleViews(mStripGroupTitles, mStripGroupTitlesToRender);
    }

    /**
     * @param view The {@link StripLayoutView} to make fully visible.
     * @return a 1-D vector on the X axis of the window coordinate system that can make the tab
     *     fully visible.
     */
    private float calculateDeltaToMakeViewVisible(@Nullable StripLayoutView view) {
        if (view == null) return 0.f;
        // These are always in view.
        if (view.equals(mNewTabButton)) return 0.f;
        if (view instanceof StripLayoutTab tab && tab.getIsPinned()) return 0.f;

        // 1. Calculate the bounds to fully show the regular view on the left/right side of the
        // strip.
        final float rightBound = getFullyVisibleRightUnpinnedBound();
        final float leftBound = getFullyVisibleLeftUnpinnedBound();

        // 2. Calculate vectors from the view's ideal position to the farthest left/right point
        // where the view can be visible.
        // These are 1-D vectors on the X axis of the window coordinate system.
        if (view instanceof TintedCompositorButton closeButton
                && closeButton.getParentView() instanceof StripLayoutTab stripTab) {
            view = stripTab;
        }
        float optimalLeft = view.getIdealX();
        float totalViewWidth = getUnpinnedTabWidth();
        if (view instanceof StripLayoutTab stripTab) {
            if (stripTab.isSplit()) {
                StripLayoutTab partner = StripLayoutUtils.findSplitPartner(mStripTabs, stripTab);
                if (partner != null) {
                    float minLeft = Math.min(stripTab.getIdealX(), partner.getIdealX());
                    float maxRight =
                            Math.max(
                                    stripTab.getIdealX() + stripTab.getWidth(),
                                    partner.getIdealX() + partner.getWidth());
                    optimalLeft = minLeft;
                    totalViewWidth = maxRight - minLeft;
                } else {
                    totalViewWidth = stripTab.getWidth();
                }
            } else if (LocalizationUtils.isLayoutRtl()) {
                optimalLeft += view.getWidth() - totalViewWidth;
            }
        }
        final float deltaToFarLeft = leftBound - optimalLeft;
        final float deltaToFarRight = rightBound - totalViewWidth - optimalLeft;

        // 3. The following case means the view is already completely in the visible area of the
        // strip, i.e., it needs to be:
        // moved left to reach the far left point, and
        // moved right to reach the far right point.
        if (deltaToFarLeft < 0 && deltaToFarRight > 0) return 0.f;

        // 4. Return the vector with less distance for the view to travel.
        return Math.abs(deltaToFarLeft) < Math.abs(deltaToFarRight)
                ? deltaToFarLeft
                : deltaToFarRight;
    }

    void setTabAtPositionForTesting(StripLayoutTab tab) {
        mTabAtPositionForTesting = tab;
    }

    @Nullable StripLayoutTab getTabAtPosition(float x) {
        return (StripLayoutTab) getViewAtPositionX(x, false);
    }

    @Nullable StripLayoutView getViewAtPositionX(float x, boolean includeGroupTitles) {
        if (mTabAtPositionForTesting != null) {
            return mTabAtPositionForTesting;
        }

        // Views are only hidden once they're completely out of the visible region. Since tabs are
        // wider than the NTB (which is roughly where the end-fade begins), it is possible for a tab
        // to be visible while having its touch target partially past the NTB. Visible tabs are
        // considered clickable, so manually suppress clicks beyond the NTB to prevent this.
        if (LocalizationUtils.isLayoutRtl()) {
            if (x <= mNewTabButton.getDrawX() + mNewTabButton.getWidth()) return null;
        } else {
            if (x >= mNewTabButton.getDrawX()) return null;
        }

        return StripLayoutUtils.findViewAtPositionX(mStripViews, x, includeGroupTitles);
    }

    public boolean getInReorderModeForTesting() {
        return mReorderDelegate.getInReorderMode();
    }

    /**
     * Returns the view that a touch click at ({@code x}, {@code y}) would reach, without clicking.
     */
    public @Nullable StripLayoutView getClickedViewForTesting(float x, float y) {
        return hitTest(x, y, MotionEventUtils.MOTION_EVENT_BUTTON_NONE);
    }

    public void startReorderModeAtIndexForTesting(int index) {
        StripLayoutTab tab = mStripTabs[index];
        updateStrip();
        float x = tab.getDrawX() + (tab.getWidth() / 2);
        startReorderMode(x, 0, tab, ReorderType.DRAG_WITHIN_STRIP);
    }

    @Override
    public void setCompositorButtonsVisible(boolean visible) {
        float endOpacity = visible ? 1.f : 0.f;

        CompositorAnimator.ofFloatProperty(
                        mUpdateHost.getAnimationHandler(),
                        mNewTabButton,
                        CompositorButton.OPACITY,
                        mNewTabButton.getOpacity(),
                        endOpacity,
                        ANIM_BUTTONS_FADE_MS)
                .start();
        if (mTrailingButtonDelegate != null) {
            mTrailingButtonDelegate.fadeCompositorButtons(visible);
        }
    }

    /**
     * @param id The id of the tab.
     * @param shouldShowOutline Whether the tab outline should be shown.
     * @return The outline color if the tab will show its Tab Group Indicator outline. {@code
     *     Color.TRANSPARENT} otherwise.
     */
    protected @ColorInt int getSelectedOutlineGroupTint(int id, boolean shouldShowOutline) {
        if (!shouldShowOutline) return Color.TRANSPARENT;

        Tab tab = getTabById(id);
        if (tab == null) return Color.TRANSPARENT;

        StripLayoutGroupTitle groupTitle = findGroupTitle(tab.getTabGroupId());
        if (groupTitle == null) return Color.TRANSPARENT;

        return groupTitle.getTint();
    }

    /**
     * @param stripLayoutTab The current {@link StripLayoutTab}.
     * @return Whether the tab outline should be shown. True if 1. the tab is grouped and active and
     *     2. the folio container is attached. False otherwise.
     */
    protected boolean shouldShowTabOutline(StripLayoutTab stripLayoutTab) {
        // Return false if null tab (e.g. placeholders have invalid tab IDs), split, ungrouped, or
        // temporarily hidden while delete dialog is showing.
        // TODO(crbug.com/590251597): Support unified Tab Group outline around Split Views in
        // TabStripSceneLayer so outlines do not draw down the inner seam.
        Tab tab = getTabById(stripLayoutTab.getTabId());
        if (tab == null
                || tab.getSplitTabId() != null
                || mModel == null
                || !mModel.isTabInTabGroup(tab)
                || assumeNonNull(tab.getTabGroupId()).equals(mGroupIdToHideSupplier.get())) {
            return false;
        }

        // Show tab outline when tab is in group with folio attached and 1. tab is active or 2.
        // tab is in foreground (e.g. the previously active tab in destination strip).
        return stripLayoutTab.getFolioAttached()
                && (isActiveTab(stripLayoutTab.getTabId())
                        || StripLayoutTabDelegate.isTabVisible(stripLayoutTab));
    }

    private void handleReorderAutoScrolling(long time) {
        if (!mReorderDelegate.getInReorderMode()) return;
        if (hasPendingOrRunningCloseAnimations()) finishAnimations();
        float leftBound = getFullyVisibleLeftUnpinnedBound();
        float rightBound = getFullyVisibleRightUnpinnedBound();
        mReorderDelegate.updateReorderPositionAutoScroll(
                mStripViews, mStripGroupTitles, mStripTabs, time, leftBound, rightBound);
    }

    private @Nullable Tab getTabById(int tabId) {
        return mModel == null ? null : mModel.getTabById(tabId);
    }

    /** Returns the ID of the active tab determined by {@link TabModel#index()}. */
    private @TabId int getActiveTabId() {
        if (mModel == null) return Tab.INVALID_TAB_ID;

        int index = mModel.index();
        if (index == TabModel.INVALID_TAB_INDEX) return Tab.INVALID_TAB_ID;

        Tab tab = mModel.getTabAt(index);
        if (tab == null) return Tab.INVALID_TAB_ID;

        return tab.getId();
    }

    /**
     * Distinct from {@link #getActiveTabId}, since this doesn't find the ID for the active tab in
     * the {@link TabModel}, but rather the ID of the {@link StripLayoutTab} that is currently
     * locally marked as activated (through {@link StripLayoutTab#getIsActivated()}).
     *
     * @return the ID of the {@link StripLayoutTab} for which {@link StripLayoutTab#getIsActivated}
     *     was true.
     */
    private @TabId int findActivatedStripTabId() {
        for (int i = 0; i < mStripTabs.length; i++) {
            final StripLayoutTab tab = mStripTabs[i];
            if (tab.getIsActivated()) return tab.getTabId();
        }
        return Tab.INVALID_TAB_ID;
    }

    @VisibleForTesting
    int getActiveStripTabIndex() {
        return mTabStateInitialized ? findIndexForTab(getActiveTabId()) : mActiveTabIndexOnStartup;
    }

    private @Nullable StripLayoutTab getActiveStripTab() {
        int index = getActiveStripTabIndex();

        return index >= 0 && index < mStripTabs.length ? mStripTabs[index] : null;
    }

    private boolean isActiveTab(int id) {
        return id != Tab.INVALID_TAB_ID && id == getActiveTabId();
    }

    protected void scrollTabToView(long time, boolean requestUpdate) {
        bringActiveTabToVisibleArea(time, /* animate= */ true);
        if (requestUpdate) mUpdateHost.requestUpdate();
    }

    /**
     * Updates the notification bubble for a set of tabs and group title if collapsed. Tabs passed
     * in this call all belong to same group.
     *
     * @param tabIdsToBeUpdated The set of tab IDs to update the notification bubble for.
     * @param hasUpdate Whether there is an update to the notification bubble.
     */
    @Override
    public void updateTabStripNotificationBubble(
            Set<Integer> tabIdsToBeUpdated, boolean hasUpdate) {
        boolean showIph =
                mTabStripIphController != null
                        && mTabStripIphController.wouldTriggerIph(
                                IphType.GROUP_TITLE_NOTIFICATION_BUBBLE);

        StripLayoutGroupTitle collapsedGroupTitle = null;
        for (int tabId : tabIdsToBeUpdated) {
            Tab tab = getTabById(tabId);
            final StripLayoutTab stripTab = findTabById(tabId);

            // Skip invalid tabs or the active tab when showing updates.
            if (tab == null || stripTab == null || (isActiveTab(tabId) && hasUpdate)) continue;

            TabGroupId tabGroupId = tab.getTabGroupId();
            final StripLayoutGroupTitle groupTitle = findGroupTitle(tabGroupId);
            boolean tabBubbleChanged = stripTab.getNotificationBubbleShown() != hasUpdate;
            if (tabBubbleChanged) {
                stripTab.setNotificationBubbleShown(hasUpdate);
                setAccessibilityDescription(stripTab, tab);
                if (mLayerTitleCache != null) mLayerTitleCache.updateTabBubble(tabId, hasUpdate);
                mUpdateHost.requestUpdate();

                if (groupTitle != null && !groupTitle.isCollapsed() && hasUpdate && showIph) {
                    mQueuedIphList.add(
                            () ->
                                    attemptToShowTabStripIph(
                                            groupTitle,
                                            stripTab,
                                            IphType.TAB_NOTIFICATION_BUBBLE,
                                            /* enableSnoozeMode= */ false));
                }
            }
            if (groupTitle != null && groupTitle.isCollapsed()) {
                collapsedGroupTitle = groupTitle;
            }
        }

        if (collapsedGroupTitle != null) {
            boolean shouldShowGroupBubble = hasUpdate || hasDirtyTabInGroup(collapsedGroupTitle);
            if (collapsedGroupTitle.getNotificationBubbleShown() != shouldShowGroupBubble) {
                collapsedGroupTitle.setNotificationBubbleShown(shouldShowGroupBubble);
                updateGroupTextAndSharedState(collapsedGroupTitle, /* resizeStrip= */ true);
                if (shouldShowGroupBubble && showIph) {
                    final StripLayoutGroupTitle groupTitleForIph = collapsedGroupTitle;
                    mQueuedIphList.add(
                            () ->
                                    attemptToShowTabStripIph(
                                            groupTitleForIph,
                                            /* tab= */ null,
                                            IphType.GROUP_TITLE_NOTIFICATION_BUBBLE,
                                            /* enableSnoozeMode= */ false));
                }
                mUpdateHost.requestUpdate();
            }
        }
    }

    private boolean hasDirtyTabInGroup(StripLayoutGroupTitle groupTitle) {
        if (mModel == null) return false;
        for (StripLayoutTab tab :
                StripLayoutUtils.getGroupedTabs(mModel, mStripTabs, groupTitle.getTabGroupId())) {
            if (tab.getNotificationBubbleShown()) return true;
        }
        return false;
    }

    @Override
    public void updateTabCardLabels(Map<Integer, @Nullable TabCardLabelData> labelData) {
        // Not implemented for tablet tab strip.
    }

    @Override
    public void updateTabGroupCardLabels(Map<Token, @Nullable TabCardLabelData> labelData) {
        // Not implemented for tablet tab strip.
    }

    @SuppressLint("HandlerLeak")
    private class StripTabEventHandler extends Handler {
        @Override
        public void handleMessage(Message m) {
            switch (m.what) {
                case MESSAGE_UPDATE_SPINNER:
                    mUpdateHost.requestUpdate();
                    break;
                case MESSAGE_HOVER_CARD:
                    showHoverCardView(/* isDelayedCall= */ true);
                    mUpdateHost.requestUpdate();
                    break;
                default:
                    assert false : "StripTabEventHandler got unknown message " + m.what;
            }
        }
    }

    private class TabLoadTrackerCallbackImpl implements TabLoadTrackerCallback {
        @Override
        public void loadStateChanged(int id) {
            mUpdateHost.requestUpdate();
        }
    }

    /**
     * Sets the current scroll offset of the TabStrip.
     *
     * @param offset The offset to set the TabStrip's scroll position to; it's a 1-D vector on the X
     *     axis under the dynamic coordinate system used by {@link ScrollDelegate}.
     */
    public void setScrollOffsetForTesting(float offset) {
        mScrollDelegate.setNonClampedScrollOffsetForTesting(offset); // IN-TEST
        updateStrip();
    }

    /**
     * Sets the direction and distance for scrolling the tab strip.
     *
     * @param delta a 1-D vector under the window coordinate system; it can be on the X axis or the
     *     Y axis, depending on {@code isDeltaHorizontal}
     * @param isDeltaHorizontal whether {@code delta} is on the X axis
     * @param shouldAnimate whether to animate the scrolling
     * @param time the current time of the app, in ms
     */
    private void setScrollForScrollingTabStacker(
            float delta, boolean isDeltaHorizontal, boolean shouldAnimate, long time) {
        if (delta == 0.f) return;

        // The "delta" parameter is a 1-D vector under the window coordinate system.
        // Before passing it to ScrollDelegate, we must transform it in accordance with
        // ScrollDelegate's dynamic coordinate system.
        // Please see ScrollDelegate's class doc for details on the two coordinate systems.
        float deltaForScrollDelegate =
                isDeltaHorizontal
                        ? MathUtils.flipSignIf(delta, LocalizationUtils.isLayoutRtl())
                        : delta;

        mScrollDelegate.startScroll(time, deltaForScrollDelegate, shouldAnimate);
    }

    /** Scrolls to the active tab if it's not fully visible. */
    private void bringActiveTabToVisibleArea(long time, boolean animate) {
        bringViewToVisibleArea(getActiveStripTab(), time, animate);
    }

    /** Scrolls to {@code view} if it's not fully visible. */
    private void bringViewToVisibleArea(
            @Nullable StripLayoutView view, long time, boolean animate) {
        if (mWidth == 0) return;
        float delta = calculateDeltaToMakeViewVisible(view);
        setScrollForScrollingTabStacker(delta, /* isDeltaHorizontal= */ true, animate, time);
    }

    private boolean isViewCompletelyVisible(StripLayoutView view) {
        boolean isPinned = (view instanceof StripLayoutTab tab) && tab.getIsPinned();
        float leftBound =
                isPinned ? getFullyVisibleLeftBound() : getFullyVisibleLeftUnpinnedBound();
        float rightBound =
                isPinned ? getFullyVisibleRightBound() : getFullyVisibleRightUnpinnedBound();
        float viewStart = 0f;
        float viewEnd = 0f;
        if (view instanceof StripLayoutTab tab) {
            viewStart = tab.getDrawX();
            viewEnd = tab.getDrawX() + tab.getWidth();
        } else {
            StripLayoutGroupTitle groupTitle = (StripLayoutGroupTitle) view;
            viewStart = groupTitle.getPaddedX();
            viewEnd = groupTitle.getPaddedX() + groupTitle.getPaddedWidth();
        }
        return view.isVisible() && viewStart > leftBound && viewEnd < rightBound;
    }

    /**
     * Determines whether a drawn view is completely outside of the visible area of the tab strip.
     *
     * @param view The {@link StripLayoutView} whose visibility is determined.
     * @return {@code true} if the view is completely hidden, {@code false} otherwise.
     */
    @VisibleForTesting
    boolean isViewCompletelyHidden(StripLayoutView view) {
        if (!view.isVisible()) return true;
        if (view instanceof StripLayoutGroupTitle groupTitle) {
            // TODO(crbug.com/520018084): Unify unpinned visible bound checks for group titles.
            return groupTitle.getPaddedX() + groupTitle.getPaddedWidth() <= getVisibleLeftBound()
                    || groupTitle.getPaddedX() >= getVisibleRightBound();
        }
        boolean isPinned = (view instanceof StripLayoutTab tab) && tab.getIsPinned();
        return isViewCompletelyHiddenAt(view.getDrawX(), view.getWidth(), isPinned);
    }

    /**
     * Determines whether a view will be completely outside of the visible area of the tab strip
     * once it reaches its ideal position.
     *
     * @param view The {@link StripLayoutView} whose visibility will be determined.
     * @return {@code true} if the view will be completely hidden, {@code false} otherwise.
     */
    private boolean willViewBeCompletelyHidden(StripLayoutView view) {
        boolean isPinned = (view instanceof StripLayoutTab tab) && tab.getIsPinned();
        return isViewCompletelyHiddenAt(view.getIdealX(), view.getWidth(), isPinned);
    }

    private boolean isViewCompletelyHiddenAt(float viewX, float viewWidth, boolean isPinned) {
        float leftBound =
                isPinned ? getFullyVisibleLeftBound() : getFullyVisibleLeftUnpinnedBound();
        float rightBound =
                isPinned ? getFullyVisibleRightBound() : getFullyVisibleRightUnpinnedBound();
        // Check if the tab is outside the visible bounds to the left...
        return viewX + viewWidth <= leftBound
                // ... or to the right.
                || viewX >= rightBound;
    }

    /** Returns The width of the tab strip. */
    float getWidthForTesting() {
        return mWidth;
    }

    /** Returns the margin reserved at the start of the strip. */
    float getReservedStartMarginForTesting() {
        return mReservedStartMargin;
    }

    float getUnpinnedTabWidth() {
        return assumeNonNull(mCachedTabWidthSupplier.get());
    }

    /**
     * Returns The strip's scroll offset limit (a 1-D vector along the X axis, under the dynamic
     * coordinate system used by {@link ScrollDelegate}).
     */
    float getScrollOffsetLimitForTesting() {
        return mScrollDelegate.getScrollOffsetLimitForTesting(); // IN-TEST
    }

    /** Returns the reorder start margin for testing. */
    float getReorderStartMarginForTesting() {
        return mScrollDelegate.getReorderStartMargin(); // IN-TEST
    }

    /** Returns The scroller. */
    StackScroller getScrollerForTesting() {
        return mScrollDelegate.getScrollerForTesting(); // IN-TEST
    }

    /** Returns An array containing the StripLayoutTabs. */
    StripLayoutTab[] getStripLayoutTabsForTesting() {
        return mStripTabs;
    }

    /** Set the value of mStripTabs for testing */
    void setStripLayoutTabsForTesting(StripLayoutTab[] stripTabs) {
        this.mStripTabs = stripTabs;
    }

    /** Returns An array containing the StripLayoutViews. */
    StripLayoutView[] getStripLayoutViewsForTesting() {
        return mStripViews;
    }

    /** Returns The currently interacting tab. */
    @Nullable StripLayoutTab getInteractingTabForTesting() {
        return mReorderDelegate.getInteractingTabForTesting(); // IN-TEST
    }

    /** Returns The view that we'll delay enter reorder mode for. */
    @Nullable StripLayoutView getDelayedReorderViewForTesting() {
        return mDelayedReorderView;
    }

    Set<StripLayoutTab> getClosingTabsForTesting() {
        return mClosingTabs;
    }

    Set<StripLayoutGroupTitle> getClosingGroupTitlesForTesting() {
        return mClosingGroupTitles;
    }

    @Nullable Animator getRunningAnimatorForTesting() {
        return mRunningAnimator;
    }

    void setRunningAnimatorForTesting(Animator animator) {
        mRunningAnimator = animator;
    }

    protected float getLastReorderXForTesting() {
        return mReorderDelegate.getLastReorderXForTesting();
    }

    protected void setInReorderModeForTesting(boolean inReorderMode) {
        mReorderDelegate.setInReorderModeForTesting(inReorderMode);
    }

    void setReorderDelegateForTesting(ReorderDelegate delegate) {
        mReorderDelegate = delegate;
    }

    ReorderDelegate getReorderDelegateForTesting() {
        return mReorderDelegate;
    }

    void finishScrollForTesting() {
        updateScrollOffsetLimits();
        mScrollDelegate.finishScrollForTesting();
    }

    boolean getIsStripScrollInProgressForTesting() {
        return mIsStripScrollInProgress;
    }

    void setPendingMouseTabClosureForTesting(boolean pendingMouseTabClosure) {
        mPendingMouseTabClosure = pendingMouseTabClosure;
    }

    boolean getPendingMouseTabClosureForTesting() {
        return mPendingMouseTabClosure;
    }

    SettableNullableObservableSupplier<TabGroupId> getGroupIdToHideSupplierForTesting() {
        return mGroupIdToHideSupplier;
    }

    void rebuildStripTabsForTesting() {
        rebuildStripTabs(/* deferAnimations= */ true);
    }

    private void setAccessibilityDescription(@Nullable StripLayoutTab stripTab, @Nullable Tab tab) {
        if (tab != null) setAccessibilityDescription(stripTab, tab.getTitle(), tab.isHidden());
    }

    /**
     * Set the accessibility description of a {@link StripLayoutTab}.
     *
     * @param stripTab The StripLayoutTab to set the accessibility description.
     * @param title The title of the tab.
     * @param isHidden Current visibility state of the Tab.
     */
    private void setAccessibilityDescription(
            @Nullable StripLayoutTab stripTab, @Nullable String title, boolean isHidden) {
        if (stripTab == null) return;

        @StringRes
        int resId =
                getTabAccessibilityLabelRes(
                        stripTab.getIsPinned(),
                        stripTab.getNotificationBubbleShown(),
                        isHidden,
                        stripTab.getIsMultiSelected(),
                        TabUtils.getMediaStateForAlert(stripTab.getAlertState()));

        if (!stripTab.needsAccessibilityDescriptionUpdate(title, resId)) {
            // The resulting accessibility description would be the same as the current description,
            // so skip updating it to avoid having to read resources unnecessarily.
            return;
        }

        final String description = mContext.getString(resId, title);
        stripTab.setAccessibilityDescription(description, title, resId);
    }

    /**
     * Get the accessibility description string resource of a {@link StripLayoutTab}.
     *
     * @param isPinned Whether the tab is pinned.
     * @param notificationShown Whether the tab has notification shown.
     * @param isHidden Current visibility state of the Tab.
     * @param isMultiSelected Whether the tab is multi-selected.
     * @param mediaState The {@link MediaState} state of the tab.
     */
    private @StringRes int getTabAccessibilityLabelRes(
            boolean isPinned,
            boolean notificationShown,
            boolean isHidden,
            boolean isMultiSelected,
            @MediaState int mediaState) {
        if (notificationShown) {
            return R.string.accessibility_tabstrip_tab_notification;
        }

        if (mediaState != MediaState.NONE) {
            return getMediaTabAccessibilityLabelRes(
                    isHidden, isMultiSelected, isPinned, mediaState);
        }

        return getSimpleTabAccessibilityLabelRes(isHidden, isMultiSelected, isPinned);
    }

    private @StringRes int getMediaTabAccessibilityLabelRes(
            boolean isHidden,
            boolean isMultiSelected,
            boolean isPinned,
            @MediaState int mediaState) {
        if (isHidden) {
            if (isPinned) {
                if (isMultiSelected) {
                    return getMediaAccessibilityString(
                            mediaState,
                            mIncognito,
                            R.string.accessibility_tabstrip_tab_multiselected_pinned_audible,
                            R.string.accessibility_tabstrip_tab_multiselected_pinned_muted,
                            R.string.accessibility_tabstrip_tab_multiselected_pinned_recording,
                            R.string.accessibility_tabstrip_tab_multiselected_pinned_sharing,
                            R.string
                                    .accessibility_tabstrip_tab_multiselected_pinned_picture_in_picture,
                            R.string
                                    .accessibility_tabstrip_tab_multiselected_pinned_audible_incognito,
                            R.string
                                    .accessibility_tabstrip_tab_multiselected_pinned_muted_incognito,
                            R.string
                                    .accessibility_tabstrip_tab_multiselected_pinned_recording_incognito,
                            R.string
                                    .accessibility_tabstrip_tab_multiselected_pinned_sharing_incognito,
                            R.string
                                    .accessibility_tabstrip_tab_multiselected_pinned_picture_in_picture_incognito);
                } else {
                    return getMediaAccessibilityString(
                            mediaState,
                            mIncognito,
                            R.string.accessibility_tabstrip_tab_pinned_audible,
                            R.string.accessibility_tabstrip_tab_pinned_muted,
                            R.string.accessibility_tabstrip_tab_pinned_recording,
                            R.string.accessibility_tabstrip_tab_pinned_sharing,
                            R.string.accessibility_tabstrip_tab_pinned_picture_in_picture,
                            R.string.accessibility_tabstrip_tab_pinned_audible_incognito,
                            R.string.accessibility_tabstrip_tab_pinned_muted_incognito,
                            R.string.accessibility_tabstrip_tab_pinned_recording_incognito,
                            R.string.accessibility_tabstrip_tab_pinned_sharing_incognito,
                            R.string
                                    .accessibility_tabstrip_tab_pinned_picture_in_picture_incognito);
                }
            } else {
                if (isMultiSelected) {
                    return getMediaAccessibilityString(
                            mediaState,
                            mIncognito,
                            R.string.accessibility_tabstrip_tab_multiselected_audible,
                            R.string.accessibility_tabstrip_tab_multiselected_muted,
                            R.string.accessibility_tabstrip_tab_multiselected_recording,
                            R.string.accessibility_tabstrip_tab_multiselected_sharing,
                            R.string.accessibility_tabstrip_tab_multiselected_picture_in_picture,
                            R.string.accessibility_tabstrip_tab_multiselected_audible_incognito,
                            R.string.accessibility_tabstrip_tab_multiselected_muted_incognito,
                            R.string.accessibility_tabstrip_tab_multiselected_recording_incognito,
                            R.string.accessibility_tabstrip_tab_multiselected_sharing_incognito,
                            R.string
                                    .accessibility_tabstrip_tab_multiselected_picture_in_picture_incognito);
                } else {
                    return getMediaAccessibilityString(
                            mediaState,
                            mIncognito,
                            R.string.accessibility_tabstrip_tab_audible,
                            R.string.accessibility_tabstrip_tab_muted,
                            R.string.accessibility_tabstrip_tab_recording,
                            R.string.accessibility_tabstrip_tab_sharing,
                            R.string.accessibility_tabstrip_tab_picture_in_picture,
                            R.string.accessibility_tabstrip_tab_audible_incognito,
                            R.string.accessibility_tabstrip_tab_muted_incognito,
                            R.string.accessibility_tabstrip_tab_recording_incognito,
                            R.string.accessibility_tabstrip_tab_sharing_incognito,
                            R.string.accessibility_tabstrip_tab_picture_in_picture_incognito);
                }
            }
        } else {
            if (isPinned) {
                return getMediaAccessibilityString(
                        mediaState,
                        mIncognito,
                        R.string.accessibility_tabstrip_tab_selected_pinned_audible,
                        R.string.accessibility_tabstrip_tab_selected_pinned_muted,
                        R.string.accessibility_tabstrip_tab_selected_pinned_recording,
                        R.string.accessibility_tabstrip_tab_selected_pinned_sharing,
                        R.string.accessibility_tabstrip_tab_selected_pinned_picture_in_picture,
                        R.string.accessibility_tabstrip_tab_selected_pinned_audible_incognito,
                        R.string.accessibility_tabstrip_tab_selected_pinned_muted_incognito,
                        R.string.accessibility_tabstrip_tab_selected_pinned_recording_incognito,
                        R.string.accessibility_tabstrip_tab_selected_pinned_sharing_incognito,
                        R.string
                                .accessibility_tabstrip_tab_selected_pinned_picture_in_picture_incognito);
            } else {
                return getMediaAccessibilityString(
                        mediaState,
                        mIncognito,
                        R.string.accessibility_tabstrip_tab_selected_audible,
                        R.string.accessibility_tabstrip_tab_selected_muted,
                        R.string.accessibility_tabstrip_tab_selected_recording,
                        R.string.accessibility_tabstrip_tab_selected_sharing,
                        R.string.accessibility_tabstrip_tab_selected_picture_in_picture,
                        R.string.accessibility_tabstrip_tab_selected_audible_incognito,
                        R.string.accessibility_tabstrip_tab_selected_muted_incognito,
                        R.string.accessibility_tabstrip_tab_selected_recording_incognito,
                        R.string.accessibility_tabstrip_tab_selected_sharing_incognito,
                        R.string.accessibility_tabstrip_tab_selected_picture_in_picture_incognito);
            }
        }
    }

    private @StringRes int getSimpleTabAccessibilityLabelRes(
            boolean isHidden, boolean isMultiSelected, boolean isPinned) {
        @StringRes
        int pinnedUnselected =
                mIncognito
                        ? R.string.accessibility_tabstrip_tab_pinned_incognito
                        : R.string.accessibility_tabstrip_tab_pinned;
        @StringRes
        int pinnedSelected =
                mIncognito
                        ? R.string.accessibility_tabstrip_tab_pinned_selected_incognito
                        : R.string.accessibility_tabstrip_tab_pinned_selected;
        @StringRes
        int unpinnedUnselected =
                mIncognito
                        ? R.string.accessibility_tabstrip_tab_incognito
                        : R.string.accessibility_tabstrip_tab;
        @StringRes
        int unpinnedSelected =
                mIncognito
                        ? R.string.accessibility_tabstrip_tab_selected_incognito
                        : R.string.accessibility_tabstrip_tab_selected;

        @StringRes
        int multiselected =
                mIncognito
                        ? R.string.accessibility_tabstrip_tab_multiselected_incognito
                        : R.string.accessibility_tabstrip_tab_multiselected;

        @StringRes
        int multiselectedPinned =
                mIncognito
                        ? R.string.accessibility_tabstrip_tab_multiselected_pinned_incognito
                        : R.string.accessibility_tabstrip_tab_multiselected_pinned;

        // An active tab is always considered part of multi-selection, and so does not need to have
        // a separate string.
        if (isHidden) {
            if (isPinned) {
                if (isMultiSelected) {
                    return multiselectedPinned;
                } else {
                    return pinnedUnselected;
                }
            } else {
                if (isMultiSelected) {
                    return multiselected;
                } else {
                    return unpinnedUnselected;
                }
            }
        } else {
            if (isPinned) {
                return pinnedSelected;
            } else {
                return unpinnedSelected;
            }
        }
    }

    private @StringRes int getMediaAccessibilityString(
            @MediaState int mediaState,
            boolean isIncognito,
            @StringRes int audible,
            @StringRes int muted,
            @StringRes int recording,
            @StringRes int sharing,
            @StringRes int pictureInPicture,
            @StringRes int audibleIncognito,
            @StringRes int mutedIncognito,
            @StringRes int recordingIncognito,
            @StringRes int sharingIncognito,
            @StringRes int pictureInPictureIncognito) {
        if (isIncognito) {
            switch (mediaState) {
                case MediaState.AUDIBLE:
                    return audibleIncognito;
                case MediaState.MUTED:
                    return mutedIncognito;
                case MediaState.RECORDING:
                    return recordingIncognito;
                case MediaState.SHARING:
                    return sharingIncognito;
                case MediaState.PICTURE_IN_PICTURE:
                    return pictureInPictureIncognito;
                default:
                    assert false : "Invalid media state: " + mediaState;
                    return 0;
            }
        } else {
            switch (mediaState) {
                case MediaState.AUDIBLE:
                    return audible;
                case MediaState.MUTED:
                    return muted;
                case MediaState.RECORDING:
                    return recording;
                case MediaState.SHARING:
                    return sharing;
                case MediaState.PICTURE_IN_PICTURE:
                    return pictureInPicture;
                default:
                    assert false : "Invalid media state: " + mediaState;
                    return 0;
            }
        }
    }

    // ============================================================================================
    // Drag and Drop View Delegate.
    // ============================================================================================

    /**
     * Handles a link drag entering the tab strip.
     *
     * @param xDp The x-coordinate of the drag event in dp.
     */
    public void handleLinkDragEnter(float xDp) {
        updateLinkDropIndicator(xDp);
    }

    /**
     * Handles a link drag moving within the tab strip.
     *
     * @param xDp The x-coordinate of the drag event in dp.
     */
    public void handleLinkDragWithin(float xDp) {
        updateLinkDropIndicator(xDp);
    }

    /** Handles a link drag leaving the tab strip or ending. */
    public void handleLinkDragExit() {
        hideLinkDropIndicator();
    }

    /**
     * Handles a link dropped onto the tab strip. If it's dropped onto the middle of a tab, the link
     * is loaded into that tab. Otherwise, it's opened in a new, active tab at the drop position.
     * See {@link #getLinkDropTabToLoadInto(float)} and {@link #getLinkInsertionView(float)}.
     *
     * @param xDp The x-coordinate of the drop event in dp.
     * @param url The URL extracted from the drop data.
     */
    public void handleLinkDrop(float xDp, GURL url) {
        hideLinkDropIndicator();
        if (!canHandleLinkDrop()) return;
        LoadUrlParams params = new LoadUrlParams(url, PageTransition.LINK);

        // Attempt to navigate to the link in an existing tab.
        StripLayoutTab stripTab = getLinkDropTabToLoadInto(xDp);
        Tab tab = stripTab != null ? mModel.getTabById(stripTab.getTabId()) : null;
        if (tab != null) {
            // Select first so that a frozen tab is restored before loading the URL into it.
            selectTabById(tab.getId());
            tab.loadUrl(params);
            return;
        }

        // Otherwise, navigate to the link in a new tab.
        StripLayoutView next = getLinkInsertionView(xDp);
        int index = getLinkInsertIndex(next);

        // A grouped tab is always right after its group's title or another tab of its group, so a
        // new tab inserted right before it joins its group. Resolve the position within the group
        // before the new tab shifts the model indices.
        Tab nextTab =
                next instanceof StripLayoutTab nextStripTab
                        ? mModel.getTabById(nextStripTab.getTabId())
                        : null;
        TabGroupId groupId = nextTab != null ? nextTab.getTabGroupId() : null;
        int indexInGroup =
                nextTab != null && groupId != null ? mModel.getIndexOfTabInGroup(nextTab) : 0;

        // Use FROM_CHROME_UI rather than FROM_LINK, which ignores the index and opens the tab next
        // to the current tab. The tab model moves new tabs that would land among the pinned tabs to
        // right after them, since link tabs are never pinned.
        Tab newTab =
                mTabCreator.createNewTab(
                        params, TabLaunchType.FROM_CHROME_UI, /* parent= */ null, index);
        if (newTab == null || groupId == null) return;
        mModel.mergeListOfTabsToExistingGroup(
                Collections.singletonList(newTab),
                groupId,
                indexInGroup,
                TabGroupMergeNotificationType.DONT_NOTIFY);
    }

    /** Returns whether the drop indicator for a link drag should be drawn. */
    public boolean isLinkDropIndicatorVisible() {
        return mLinkDropIndicatorVisible;
    }

    /** Returns the x-coordinate in dp of the center of the drop indicator for a link drag. */
    public float getLinkDropIndicatorXDp() {
        return mLinkDropIndicatorXDp;
    }

    /** Returns whether a link dropped onto the tab strip can be opened. */
    @EnsuresNonNullIf({"mModel", "mTabCreator"})
    private boolean canHandleLinkDrop() {
        return mModel != null && mTabCreator != null && mTabStateInitialized;
    }

    private void updateLinkDropIndicator(float xDp) {
        boolean visible = canHandleLinkDrop();
        float indicatorXDp = visible ? computeLinkDropIndicatorXDp(xDp) : 0f;
        if (visible == mLinkDropIndicatorVisible && indicatorXDp == mLinkDropIndicatorXDp) return;
        mLinkDropIndicatorVisible = visible;
        mLinkDropIndicatorXDp = indicatorXDp;
        mRenderHost.requestRender();
    }

    private void hideLinkDropIndicator() {
        if (!mLinkDropIndicatorVisible) return;
        mLinkDropIndicatorVisible = false;
        mRenderHost.requestRender();
    }

    /**
     * Returns the x-coordinate in dp at which the drop indicator for a link dragged to the given
     * position should be centered: the center of the tab that the link would be loaded into, or the
     * center of the gap that the new tab would be inserted into.
     */
    private float computeLinkDropIndicatorXDp(float xDp) {
        StripLayoutTab tab = getLinkDropTabToLoadInto(xDp);
        if (tab != null) {
            return (getVisibleLinkDropLeadingEdge(tab) + getLinkDropTrailingEdge(tab)) / 2f;
        }

        StripLayoutView next = getLinkInsertionView(xDp);
        StripLayoutView prev = getPreviousLinkDropView(next);
        if (next == null) return prev == null ? 0f : getLinkDropTrailingEdge(prev);
        if (prev == null) return getVisibleLinkDropLeadingEdge(next);
        return (getLinkDropTrailingEdge(prev) + getVisibleLinkDropLeadingEdge(next)) / 2f;
    }

    /**
     * Returns the tab that a link dropped at the given position should be loaded into, which is the
     * tab whose middle half is under the drop. Only the part of the tab that isn't hidden under the
     * pinned tabs is used. Loading into a pinned tab is allowed.
     *
     * @param xDp The x-coordinate of the drop in dp.
     * @return The tab to load the link into, or {@code null} to open the link in a new tab.
     */
    @VisibleForTesting
    @Nullable StripLayoutTab getLinkDropTabToLoadInto(float xDp) {
        StripLayoutView view = getViewAtPositionX(xDp, /* includeGroupTitles= */ false);
        if (!(view instanceof StripLayoutTab tab) || !isLiveTab(tab)) return null;
        float fraction = getLinkDropFraction(tab, xDp);
        return fraction >= 0.25f && fraction <= 0.75f ? tab : null;
    }

    /**
     * Returns the view that a new tab for a link dropped at the given position should be inserted
     * right before, which is the first view whose midpoint is past the drop. So over a tab or a
     * group title, the leading half inserts before it and the trailing half inserts after it. After
     * an expanded title is the group's first tab, so the new tab joins the group. A collapsed
     * group's tabs are skipped, so after a collapsed title is the next view past the group. Drops
     * over the middle half of a tab load the link into that tab instead.
     *
     * @param xDp The x-coordinate of the drop in dp.
     * @return The view to insert before, or {@code null} to insert at the end of the strip.
     */
    @VisibleForTesting
    @Nullable StripLayoutView getLinkInsertionView(float xDp) {
        for (StripLayoutView view : mStripViews) {
            if (!isLinkDropCandidate(view)) continue;
            if (getLinkDropFraction(view, xDp) < 0.5f) return view;
        }
        return null;
    }

    /**
     * Returns the last pinned tab if {@code view} is unpinned, since unpinned views scroll under
     * the pinned tabs. Returns {@code null} if {@code view} is pinned or there are no pinned tabs.
     */
    private @Nullable StripLayoutTab getPinnedTabCoveringView(StripLayoutView view) {
        if (view instanceof StripLayoutTab tab && tab.getIsPinned()) return null;
        StripLayoutTab lastPinnedTab = null;
        for (StripLayoutTab tab : mStripTabs) {
            if (!tab.getIsPinned()) break;
            if (isLiveTab(tab)) lastPinnedTab = tab;
        }
        return lastPinnedTab;
    }

    /**
     * Returns the model index for a new tab inserted right before {@code next}, or at the end if
     * {@code next} is null.
     */
    private int getLinkInsertIndex(@Nullable StripLayoutView next) {
        assumeNonNull(mModel);
        if (next == null) return mModel.getCount();
        Tab tab;
        if (next instanceof StripLayoutTab stripTab) {
            tab = mModel.getTabById(stripTab.getTabId());
        } else {
            List<Tab> tabsInGroup =
                    mModel.getTabsInGroup(((StripLayoutGroupTitle) next).getTabGroupId());
            tab = tabsInGroup.isEmpty() ? null : tabsInGroup.get(0);
        }
        int index = mModel.indexOf(tab);
        return index == TabList.INVALID_TAB_INDEX ? mModel.getCount() : index;
    }

    /** Returns whether a link can be dropped next to the given view. */
    private boolean isLinkDropCandidate(StripLayoutView view) {
        if (view instanceof StripLayoutTab tab) return isLiveTab(tab);
        return !view.isDying() && !view.isDraggedOffStrip();
    }

    /**
     * Returns the closest view before {@code view} that a link can be dropped next to, or the last
     * such view if {@code view} is null. Views that are fully hidden under the pinned tabs are
     * skipped.
     */
    private @Nullable StripLayoutView getPreviousLinkDropView(@Nullable StripLayoutView view) {
        StripLayoutView previous = null;
        for (StripLayoutView candidate : mStripViews) {
            if (candidate == view) break;
            if (isLinkDropCandidate(candidate) && getVisibleLinkDropWidth(candidate) > 0f) {
                previous = candidate;
            }
        }
        return previous;
    }

    /**
     * Returns how far the given position is past the view's leading edge, as a fraction of the
     * view's width. This is negative before the view and greater than 1 after it. Only the part of
     * the view that isn't hidden under the pinned tabs is used.
     */
    private float getLinkDropFraction(StripLayoutView view, float xDp) {
        float width = getVisibleLinkDropWidth(view);
        // A view can have no visible width, e.g. while it's animating in or out, or when it's
        // fully hidden under the pinned tabs. Treat the drop as being past it, so that links are
        // never inserted before it or loaded into it.
        if (width <= 0f) return 1f;
        float distance = xDp - getVisibleLinkDropLeadingEdge(view);
        // In RTL, the leading edge is the right edge.
        return (LocalizationUtils.isLayoutRtl() ? -distance : distance) / width;
    }

    /**
     * Returns the width of the part of a view that isn't hidden under the pinned tabs. This is
     * negative or zero if the view is fully hidden.
     */
    private float getVisibleLinkDropWidth(StripLayoutView view) {
        float width = getLinkDropTrailingEdge(view) - getVisibleLinkDropLeadingEdge(view);
        return LocalizationUtils.isLayoutRtl() ? -width : width;
    }

    /**
     * Returns the leading edge of the part of a view that isn't hidden under the pinned tabs, which
     * unpinned views scroll under.
     */
    private float getVisibleLinkDropLeadingEdge(StripLayoutView view) {
        boolean isRtl = LocalizationUtils.isLayoutRtl();
        float leadingEdge = isRtl ? getLinkDropRightEdge(view) : getLinkDropLeftEdge(view);
        StripLayoutTab pinnedTab = getPinnedTabCoveringView(view);
        if (pinnedTab == null) return leadingEdge;
        return isRtl
                ? Math.min(leadingEdge, getLinkDropLeftEdge(pinnedTab))
                : Math.max(leadingEdge, getLinkDropRightEdge(pinnedTab));
    }

    /**
     * Returns the trailing edge of a view. The pinned tabs only hide the leading part of a view, so
     * this is also the trailing edge of the part that isn't hidden.
     */
    private static float getLinkDropTrailingEdge(StripLayoutView view) {
        return LocalizationUtils.isLayoutRtl()
                ? getLinkDropLeftEdge(view)
                : getLinkDropRightEdge(view);
    }

    private static float getLinkDropLeftEdge(StripLayoutView view) {
        return view instanceof StripLayoutTab tab ? tab.getTouchTargetLeft() : view.getDrawX();
    }

    private static float getLinkDropRightEdge(StripLayoutView view) {
        return view instanceof StripLayoutTab tab
                ? tab.getTouchTargetRight()
                : view.getDrawX() + view.getWidth();
    }

    public void handleDragEnter(
            float currX, float lastX, boolean isSourceStrip, boolean draggedTabIncognito) {
        finishAnimations();
        if (isSourceStrip) {
            // Drag enter event after reorder was stopped. no-op.
            if (!mReorderDelegate.getInReorderMode()) return;
            // Tab drag started reorder - update reorder to handle drag onto strip.
            mReorderDelegate.updateReorderPosition(
                    mStripViews,
                    mStripGroupTitles,
                    mStripTabs,
                    lastX,
                    /* deltaX= */ 0f,
                    ReorderType.DRAG_ONTO_STRIP);
        } else {
            // Destination strip (ie: view dragged onto another strip)
            // 1. If strip model does not match dragged view's, no-op.
            if (mIncognito != draggedTabIncognito) return;

            // 2. StartX indicates where the external drag enters the  tab strip.
            // Adjust by a half tab-width so that we target the nearest tab gap.
            float startX =
                    StripLayoutUtils.adjustXForTabDrop(
                            currX,
                            mCachedTabWidthSupplier,
                            TabStripDragHandler.isDraggingPinnedItem());

            // 3. Mark the "interacting" view. This is not the DnD dragged view, but rather the view
            // in the strip that is currently being hovered by the DnD drag.
            StripLayoutView hoveredView =
                    getViewAtPositionX(startX, /* includeGroupTitles= */ true);
            if (hoveredView == null) hoveredView = mStripViews[mStripViews.length - 1];

            // 4. Start reorder - prepare strip to indicate drop target.
            startReorderMode(startX, /* y= */ 0.f, hoveredView, ReorderType.DRAG_ONTO_STRIP);
        }
    }

    public void handleDragWithin(float x, float y, float deltaX, boolean draggedTabIncognito) {
        if (mIncognito == draggedTabIncognito) {
            drag(x, y, deltaX);
        }
    }

    public void handleDragExit(boolean isSourceStrip, boolean draggedTabIncognito) {
        finishAnimations();
        if (isSourceStrip) {
            // Drag exit event after reorder was stopped. no-op.
            if (!mReorderDelegate.getInReorderMode()) return;
            // Tab drag started reorder - update reorder to handle drag out of strip.
            // endX is inaccurate but unused.
            mReorderDelegate.updateReorderPosition(
                    mStripViews,
                    mStripGroupTitles,
                    mStripTabs,
                    /* endX= */ 0f,
                    /* deltaX= */ 0f,
                    ReorderType.DRAG_OUT_OF_STRIP);
        } else if (mIncognito == draggedTabIncognito) {
            stopReorderMode(false);
        }
    }

    /**
     * Handles merging a group of tabs into an existing tab group on drop and expands them if the
     * dropped group was collapsed.
     *
     * @param tabIds The list of tab IDs to merge into an existing group.
     * @param index The index to insert the tabs.
     * @param isCollapsed Whether the dropped group was collapsed before the drop.
     */
    public void maybeMergeToGroupOnDrop(List<Integer> tabIds, int index, boolean isCollapsed) {
        boolean mergeToGroup =
                mReorderDelegate.handleDropForExternalView(mStripGroupTitles, tabIds, index);

        // Expand strip tabs if needed.
        if (mergeToGroup && isCollapsed && mModel != null) {
            // Selects the first tab in the collapsed group. For expanded groups, the correct tab
            // should be selected during tab creation.
            TabModelUtils.setIndex(mModel, index);
            finishAnimationsAndCloseDyingTabs();
            computeAndUpdateTabWidth(/* animate= */ true, /* deferAnimations= */ false);
        }
    }

    public void stopReorderMode(boolean isDragCancelled) {
        if (mReorderDelegate.getInReorderMode()) {
            mReorderDelegate.stopReorderMode(mStripViews, mStripGroupTitles, isDragCancelled);
            updateTouchableRect();
        }
    }

    public int getTabIndexForTabDrop(float x, boolean isPinned) {
        int tabIndex = 0;
        for (int i = 0; i < mStripViews.length; i++) {
            final StripLayoutView stripView = mStripViews[i];
            final float leftEdge;
            final float rightEdge;
            boolean rtl = LocalizationUtils.isLayoutRtl();
            if (stripView instanceof StripLayoutTab tab) {
                if (tab.isCollapsed()) {
                    tabIndex++;
                    continue;
                }
                final float halfTabWidth =
                        StripLayoutUtils.getTabWidth(tab, getUnpinnedTabWidth()) / 2;
                leftEdge = tab.getTouchTargetLeft();
                rightEdge = tab.getTouchTargetRight();

                boolean hasReachedThreshold =
                        rtl ? x > rightEdge - halfTabWidth : x < leftEdge + halfTabWidth;
                if (hasReachedThreshold) {
                    return isPinned == tab.getIsPinned() ? tabIndex : getNumLivePinnedTabs();
                }
                tabIndex++;
            } else {
                final StripLayoutGroupTitle groupTitle = (StripLayoutGroupTitle) stripView;
                final float halfGroupTitleWidth = groupTitle.getWidth() / 2;
                leftEdge = groupTitle.getDrawX();
                rightEdge = leftEdge + groupTitle.getWidth();

                boolean hasReachedThreshold =
                        rtl
                                ? x > rightEdge - halfGroupTitleWidth
                                : x < leftEdge + halfGroupTitleWidth;
                if (hasReachedThreshold) {
                    return isPinned ? getNumLivePinnedTabs() : tabIndex;
                }
            }
        }
        return isPinned ? getNumLivePinnedTabs() : mStripTabs.length;
    }

    /**
     * Updates the alert state of a {@link StripLayoutTab} and its accessibility description.
     *
     * @param tab The {@link Tab} whose alert state changed.
     * @param alertState The {@link TabAlert} state of the tab.
     */
    public void onAlertStateChanged(Tab tab, @TabAlert int alertState) {
        StripLayoutTab stripLayoutTab = findTabById(tab.getId());
        // This state may get reset after the tab has already closed, so ignore if null.
        if (stripLayoutTab == null) return;
        stripLayoutTab.setAlertState(alertState);
        setAccessibilityDescription(stripLayoutTab, tab);
    }

    private boolean isViewDraggingInProgress() {
        return mTabStripDragHandler != null && mTabStripDragHandler.isViewDraggingInProgress();
    }

    // TODO(crbug.com/503472587): Use the "isDying" state instead.
    private void onWillCloseView(@Nullable StripLayoutView view) {
        if (view == null) return;

        view.setWillClose(/* willClose= */ true);
        if (view == mDelayedReorderView) resetDelayedReorderState();
        if (view == mReorderDelegate.getInteractingView()) stopReorderMode(false);
    }

    private void resetDelayedReorderState() {
        mDelayedReorderView = null;
        mDelayedReorderInitialX = 0.f;
    }

    private void resetTabCloseButtonPressedState() {
        if (mTabWithCloseButtonPressed != null) {
            mTabWithCloseButtonPressed.setClosePressed(
                    /* closePressed= */ false, MotionEventUtils.MOTION_EVENT_BUTTON_NONE);
            mTabWithCloseButtonPressed = null;
            mRenderHost.requestRender();
        }
    }

    /** Returns the keyboard-focused view, or null if there is none. */
    private @Nullable StripLayoutView getKeyboardFocusedView() {
        List<VirtualView> virtualViews = new ArrayList<>();
        getVirtualViews(virtualViews);
        for (VirtualView view : virtualViews) {
            if (view.isKeyboardFocused()) return (StripLayoutView) view;
        }
        return null;
    }

    void startDragAndDropTabForTesting(StripLayoutTab clickedTab, PointF dragStartPointF) {
        startReorderMode(
                dragStartPointF.x, dragStartPointF.y, clickedTab, ReorderType.START_DRAG_DROP);
    }

    @Nullable TabUnderlineManager getTabUnderlineManagerForTesting() {
        return mTabUnderlineManager;
    }

    TabModelObserver getTabModelObserverForTesting() {
        return mTabModelObserver;
    }
}
