// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.actor.ui;

import static java.util.Collections.emptySet;

import android.content.Context;
import android.transition.ChangeBounds;
import android.transition.Transition;
import android.transition.TransitionSet;
import android.view.LayoutInflater;
import android.view.View;
import android.view.ViewStub;
import android.widget.FrameLayout;

import org.chromium.base.Callback;
import org.chromium.base.supplier.MonotonicObservableSupplier;
import org.chromium.base.supplier.NonNullObservableSupplier;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.actor.ActorKeyedService;
import org.chromium.chrome.browser.actor.ActorKeyedServiceFactory;
import org.chromium.chrome.browser.actor.ActorTask;
import org.chromium.chrome.browser.browser_controls.BrowserControlsVisibilityManager;
import org.chromium.chrome.browser.layouts.LayoutManager;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabObscuringHandler;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;
import org.chromium.chrome.browser.ui.floating_pill.FloatingPillLayer;
import org.chromium.chrome.browser.ui.floating_pill.FloatingPillLayer.PillType;
import org.chromium.chrome.browser.ui.messages.snackbar.Snackbar;
import org.chromium.chrome.browser.ui.messages.snackbar.SnackbarManager;
import org.chromium.chrome.browser.ui.side_ui.SideUiCoordinator;
import org.chromium.chrome.browser.ui.side_ui.SideUiCoordinator.AnchorSide;
import org.chromium.chrome.browser.ui.side_ui.SideUiObserver;
import org.chromium.chrome.browser.ui.side_ui.SideUiStateProvider;
import org.chromium.components.browser_ui.widget.gesture.BackPressHandler;
import org.chromium.components.browser_ui.widget.gesture.BackPressHandlerRegistry;
import org.chromium.ui.base.ViewUtils;
import org.chromium.ui.modelutil.PropertyKey;
import org.chromium.ui.modelutil.PropertyModel;
import org.chromium.ui.modelutil.PropertyModelChangeProcessor;
import org.chromium.ui.modelutil.PropertyObservable;

import java.util.ArrayList;
import java.util.Collection;

/** Coordinates the Actor Overlay component. */
@NullMarked
public class ActorOverlayCoordinator {
    private final ActorOverlayMediator mMediator;
    private final ViewStub mViewStub;
    private final Context mContext;
    private final PropertyModel mModel;
    private final SnackbarManager mSnackbarManager;
    private final BackPressHandlerRegistry mBackPressHandlerRegistry;
    private final SnackbarManager.SnackbarController mSnackbarController;
    private final MonotonicObservableSupplier<Profile> mProfileSupplier;
    private final Callback<Profile> mProfileObserver;
    private final TabModelSelector mTabModelSelector;
    private final FloatingPillLayer mFloatingPillLayer;
    private final @Nullable SideUiStateProvider mSideUiStateProvider;
    private final PropertyObservable.PropertyObserver<PropertyKey> mModelObserver;

    private @Nullable FrameLayout mContainer;
    private @Nullable ActorOverlayView mView;
    private @Nullable PropertyModelChangeProcessor mChangeProcessor;
    private @Nullable View mHandoffButtonView;
    private @Nullable PropertyModelChangeProcessor mHandoffButtonChangeProcessor;
    private boolean mHandoffButtonInLayer;

    private @Nullable SideUiObserver mSideUiObserver;
    private @Nullable ActorKeyedService mActorKeyedService;
    private ActorKeyedService.@Nullable Observer mActorObserver;

    /**
     * Constructs the Coordinator.
     *
     * @param viewStub The ViewStub to inflate the overlay into.
     * @param tabModelSelector The TabModelSelector to observe.
     * @param browserControlsVisibilityManager The BrowserControlsVisibilityManager to observe.
     * @param floatingPillLayer Places the "Take over task" button against the browser controls.
     * @param tabObscuringHandler The TabObscuringHandler to obscure the web content.
     * @param snackbarManager The SnackbarManager to show the snackbar.
     * @param backPressHandlerRegistry The BackPressHandlerRegistry to handle back press.
     * @param layoutManagerSupplier The LayoutManager supplier to observe layout changes.
     * @param profileSupplier The Profile supplier to observe profile changes.
     * @param omniboxFocusStateSupplier Supplier for whether the omnibox currently has focus.
     * @param sideUiStateProvider The {@link SideUiStateProvider} providing state on the side UI.
     */
    public ActorOverlayCoordinator(
            ViewStub viewStub,
            TabModelSelector tabModelSelector,
            BrowserControlsVisibilityManager browserControlsVisibilityManager,
            FloatingPillLayer floatingPillLayer,
            TabObscuringHandler tabObscuringHandler,
            SnackbarManager snackbarManager,
            BackPressHandlerRegistry backPressHandlerRegistry,
            MonotonicObservableSupplier<LayoutManager> layoutManagerSupplier,
            MonotonicObservableSupplier<Profile> profileSupplier,
            NonNullObservableSupplier<Boolean> omniboxFocusStateSupplier,
            @Nullable SideUiStateProvider sideUiStateProvider) {
        mViewStub = viewStub;
        mContext = viewStub.getContext();
        mSnackbarManager = snackbarManager;
        mBackPressHandlerRegistry = backPressHandlerRegistry;
        mProfileSupplier = profileSupplier;
        mTabModelSelector = tabModelSelector;
        mFloatingPillLayer = floatingPillLayer;

        mModel =
                new PropertyModel.Builder(ActorOverlayProperties.ALL_KEYS)
                        .with(ActorOverlayProperties.VISIBLE, false)
                        .with(ActorOverlayProperties.LEFT_MARGIN, 0)
                        .with(ActorOverlayProperties.TOP_MARGIN, 0)
                        .with(ActorOverlayProperties.RIGHT_MARGIN, 0)
                        .with(ActorOverlayProperties.BOTTOM_MARGIN, 0)
                        .with(ActorOverlayProperties.ON_CLICK_LISTENER, v -> handleOnClick())
                        .with(
                                ActorOverlayProperties.ON_TAKE_OVER_CLICK_LISTENER,
                                v -> handleTakeOverTask())
                        .with(ActorOverlayProperties.TAKE_OVER_TASK_BUTTON_VISIBLE, false)
                        .with(ActorOverlayProperties.TAKE_OVER_TASK_BUTTON_OBSCURED, false)
                        .build();

        mModelObserver =
                (source, key) -> {
                    if (key == ActorOverlayProperties.TAKE_OVER_TASK_BUTTON_VISIBLE
                            || key == ActorOverlayProperties.VISIBLE) {
                        updateHandoffButton();
                    }
                };
        mModel.addObserver(mModelObserver);

        mSideUiStateProvider = sideUiStateProvider;
        if (mSideUiStateProvider != null) {
            mSideUiObserver = new MarginAdjusterForSideUi();
            mSideUiStateProvider.addObserver(mSideUiObserver);
        }

        // Empty impl, used to dismiss a named snackbar.
        mSnackbarController = new SnackbarManager.SnackbarController() {};

        mMediator =
                new ActorOverlayMediator(
                        mModel,
                        tabModelSelector,
                        browserControlsVisibilityManager,
                        tabObscuringHandler,
                        layoutManagerSupplier,
                        omniboxFocusStateSupplier,
                        this::inflateView,
                        this::showInteractionLimitedSnackbar,
                        this::dismissInteractionLimitedSnackbar);
        mBackPressHandlerRegistry.addHandler(mMediator, BackPressHandler.Type.ACTOR_OVERLAY);

        mProfileObserver = this::onProfileAdded;
        mProfileSupplier.addSyncObserverAndCallIfNonNull(mProfileObserver);
    }

    private void inflateView() {
        if (mContainer != null) return;
        mContainer = (FrameLayout) mViewStub.inflate();
        mView = mContainer.findViewById(R.id.actor_overlay_scrim);
        mChangeProcessor =
                PropertyModelChangeProcessor.create(
                        mModel,
                        new ActorOverlayViewBinder.ViewHolder(mContainer, mView),
                        ActorOverlayViewBinder::bind);
        updateHandoffButton();
    }

    /**
     * Inflates the handoff button the first time it's needed, and keeps it in the floating pill
     * layer only while it shows, i.e. with the overlay, so the layer only counts as a visible top
     * control then.
     */
    private void updateHandoffButton() {
        boolean active = mModel.get(ActorOverlayProperties.TAKE_OVER_TASK_BUTTON_VISIBLE);
        if (active) inflateHandoffButtonView();
        boolean show = active && mModel.get(ActorOverlayProperties.VISIBLE);
        if (mHandoffButtonView == null || show == mHandoffButtonInLayer) return;
        mHandoffButtonInLayer = show;
        if (show) {
            mFloatingPillLayer.addPill(mHandoffButtonView, PillType.ACTOR_TAKE_OVER);
        } else {
            mFloatingPillLayer.removePill(mHandoffButtonView);
        }
    }

    private void inflateHandoffButtonView() {
        // Only once the overlay is inflated, since the button only shows with it.
        if (mHandoffButtonView != null || mContainer == null) return;
        mHandoffButtonView =
                LayoutInflater.from(mContext)
                        .inflate(R.layout.actor_handoff_button, mContainer, false);
        mHandoffButtonChangeProcessor =
                PropertyModelChangeProcessor.create(
                        mModel, mHandoffButtonView, ActorHandoffButtonViewBinder::bind);
    }

    private class MarginAdjusterForSideUi implements SideUiObserver {

        @Override
        public @Nullable Transition onPreSideUiSpecsChange(
                SideUiCoordinator.SideUiSpecs sideUiSpecs,
                SideUiCoordinator.UiUpdateRequest request) {
            if (mContainer == null || !mModel.get(ActorOverlayProperties.VISIBLE)) {
                return null;
            }
            TransitionSet transitionSet = new TransitionSet();
            Collection<View> descendants = new ArrayList<>();
            ViewUtils.getAllDescendants(mContainer, descendants, emptySet());

            Transition transition = new ChangeBounds();
            transition.addTarget(mContainer);
            for (View view : descendants) {
                transition.addTarget(view);
            }
            transitionSet.addTransition(transition);
            return transitionSet;
        }

        @Override
        public void onSideUiSpecsChangeStarted(
                SideUiCoordinator.SideUiSpecs sideUiSpecs,
                SideUiCoordinator.UiUpdateRequest request) {
            mModel.set(
                    ActorOverlayProperties.LEFT_MARGIN,
                    sideUiSpecs.getReservedWidth(AnchorSide.LEFT));
            mModel.set(
                    ActorOverlayProperties.RIGHT_MARGIN,
                    sideUiSpecs.getReservedWidth(AnchorSide.RIGHT));
        }

        @Override
        public void onSideUiSpecsChangeCompleted(
                SideUiCoordinator.SideUiSpecs sideUiSpecs,
                SideUiCoordinator.UiUpdateRequest request) {}
    }

    private void onProfileAdded(Profile profile) {
        if (mActorKeyedService != null && mActorObserver != null) {
            mActorKeyedService.removeObserver(mActorObserver);
            mActorKeyedService = null;
            mActorObserver = null;
        }

        if (profile == null || profile.isOffTheRecord()) return;

        mActorKeyedService = ActorKeyedServiceFactory.getForProfile(profile);
        if (mActorKeyedService == null) return;

        mActorObserver = (_, _) -> mMediator.onTaskStateChanged();
        mActorKeyedService.addObserver(mActorObserver);
    }

    private void handleOnClick() {
        showInteractionLimitedSnackbar();
    }

    private void handleTakeOverTask() {
        assert mActorKeyedService != null;
        int tabId = mTabModelSelector.getCurrentTabId();
        if (tabId == Tab.INVALID_TAB_ID) return;

        Integer taskId = mActorKeyedService.getActiveTaskIdOnTab(tabId);
        if (taskId != null) {
            ActorTask task = mActorKeyedService.getTask(taskId);
            if (task != null) {
                task.takeOverTask();
            }
        }
    }

    private void showInteractionLimitedSnackbar() {
        if (mSnackbarManager.isShowing()) return;

        Snackbar snackbar =
                Snackbar.make(
                        mContext.getString(R.string.actor_overlay_snackbar_message),
                        mSnackbarController,
                        Snackbar.TYPE_NOTIFICATION,
                        Snackbar.UMA_ACTOR);
        mSnackbarManager.showSnackbar(snackbar);
    }

    private void dismissInteractionLimitedSnackbar() {
        mSnackbarManager.dismissSnackbars(mSnackbarController);
    }

    /**
     * Fades the "Take over task" button out while {@code obscured}, e.g. while the notification
     * opt-in message covers it, and back in once it is not.
     */
    public void setTakeOverTaskButtonObscured(boolean obscured) {
        mModel.set(ActorOverlayProperties.TAKE_OVER_TASK_BUTTON_OBSCURED, obscured);
    }

    /** Returns the mediator for the overlay. */
    public ActorOverlayMediator getMediator() {
        return mMediator;
    }

    boolean isViewInflatedForTesting() {
        return mContainer != null;
    }

    @Nullable FrameLayout getContainerForTesting() {
        return mContainer;
    }

    @Nullable ActorOverlayView getOverlayViewForTesting() {
        return mView;
    }

    @Nullable View getHandoffButtonViewForTesting() {
        return mHandoffButtonView;
    }

    public boolean isTakeOverTaskButtonObscuredForTesting() {
        return mModel.get(ActorOverlayProperties.TAKE_OVER_TASK_BUTTON_OBSCURED);
    }

    PropertyModel getModelForTesting() {
        return mModel;
    }

    /** Sets the visibility of the overlay for testing purposes. */
    public void showOverlayForTesting(boolean visible) {
        mMediator.setOverlayVisible(visible);
    }

    /** Cleans up the coordinator. */
    public void destroy() {
        if (mSideUiStateProvider != null && mSideUiObserver != null) {
            mSideUiStateProvider.removeObserver(mSideUiObserver);
        }
        if (mActorKeyedService != null && mActorObserver != null) {
            mActorKeyedService.removeObserver(mActorObserver);
        }
        if (mProfileSupplier != null && mProfileObserver != null) {
            mProfileSupplier.removeObserver(mProfileObserver);
        }
        mBackPressHandlerRegistry.removeHandler(mMediator);
        mMediator.destroy();
        mModel.removeObserver(mModelObserver);
        if (mChangeProcessor != null) {
            mChangeProcessor.destroy();
            mChangeProcessor = null;
        }
        if (mHandoffButtonChangeProcessor != null) {
            mHandoffButtonChangeProcessor.destroy();
            mHandoffButtonChangeProcessor = null;
        }
        if (mHandoffButtonView != null) {
            mHandoffButtonView.animate().cancel();
            if (mHandoffButtonInLayer) {
                mFloatingPillLayer.removePill(mHandoffButtonView);
                mHandoffButtonInLayer = false;
            }
        }
        mContainer = null;
        mView = null;
        mHandoffButtonView = null;
        dismissInteractionLimitedSnackbar();
    }
}
