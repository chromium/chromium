// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.
package org.chromium.chrome.browser.hub;

import static org.chromium.chrome.browser.hub.HubColorMixer.COLOR_MIXER;

import android.app.Activity;
import android.view.View;
import android.widget.Button;
import android.widget.ImageButton;

import org.chromium.base.Callback;
import org.chromium.base.supplier.NonNullObservableSupplier;
import org.chromium.base.supplier.NullableObservableSupplier;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.profiles.ProfileProvider;
import org.chromium.chrome.browser.toolbar.menu_button.MenuButton;
import org.chromium.chrome.browser.toolbar.menu_button.MenuButtonCoordinator;
import org.chromium.chrome.browser.ui.searchactivityutils.SearchActivityClient;
import org.chromium.chrome.browser.user_education.IphCommandBuilder;
import org.chromium.chrome.browser.user_education.UserEducationHelper;
import org.chromium.components.browser_ui.widget.highlight.ViewHighlighter.HighlightParams;
import org.chromium.components.browser_ui.widget.highlight.ViewHighlighter.HighlightShape;
import org.chromium.components.feature_engagement.FeatureConstants;
import org.chromium.components.feature_engagement.Tracker;
import org.chromium.ui.modelutil.PropertyModel;
import org.chromium.ui.modelutil.PropertyModelChangeProcessor;

/** Sets up the component that handles the toolbar of the Hub. */
@NullMarked
public class HubToolbarCoordinator {
    private final Callback<Boolean> mIsAnimatingObserver = this::tryToTriggerAddToGroupIph;
    private final Callback<Boolean> mBottomToolbarVisibilityObserver =
            this::onBottomToolbarVisibilityChange;
    private final HubToolbarMediator mMediator;
    private final View mSearchBoxView;
    private final MenuButtonCoordinator mMenuButtonCoordinator;
    private final MenuButton mMenuButton;
    private final UserEducationHelper mUserEducationHelper;
    private final NonNullObservableSupplier<Boolean> mIsAnimatingSupplier;
    private final NonNullObservableSupplier<Boolean> mBottomToolbarVisibilitySupplier;
    private final HubActionButtonCoordinator mActionButtonCoordinator;
    private final PropertyModel mModel;
    private final HubToolbarView mHubToolbarView;

    /**
     * Eagerly creates the component, but will not be rooted in the view tree yet.
     *
     * @param hubToolbarView The root view of this component. Inserted into hierarchy for us.
     * @param paneManager Interact with the current and all {@link Pane}s.
     * @param menuButtonCoordinator Root component for the app menu.
     * @param tracker Used to record user engagement events.
     * @param searchActivityClient A client for the search activity, used to launch search.
     * @param profileProvider Provides the regular and off-the-record profiles for this window.
     * @param hubColorMixer Mixes the Hub Overview Color.
     * @param userEducationHelper Used to show IPHs.
     * @param isHubAnimatingSupplier Supplies whether a hub layout animation is running.
     * @param bottomToolbarVisibilitySupplier Supplies bottom toolbar visibility state, can be null.
     * @param exitHubRunnable Used to exit the hub.
     * @param paneTransitionProgressSupplier Supplies the progress of a swipe or slide between
     *     panes, or null when no transition is running.
     */
    public HubToolbarCoordinator(
            Activity activity,
            HubToolbarView hubToolbarView,
            PaneManager paneManager,
            MenuButtonCoordinator menuButtonCoordinator,
            Tracker tracker,
            SearchActivityClient searchActivityClient,
            ProfileProvider profileProvider,
            HubColorMixer hubColorMixer,
            UserEducationHelper userEducationHelper,
            NonNullObservableSupplier<Boolean> isHubAnimatingSupplier,
            NonNullObservableSupplier<Boolean> bottomToolbarVisibilitySupplier,
            Runnable exitHubRunnable,
            NullableObservableSupplier<PaneTransitionProgress> paneTransitionProgressSupplier) {
        mHubToolbarView = hubToolbarView;
        mUserEducationHelper = userEducationHelper;
        mMenuButtonCoordinator = menuButtonCoordinator;
        mIsAnimatingSupplier = isHubAnimatingSupplier;
        mBottomToolbarVisibilitySupplier = bottomToolbarVisibilitySupplier;
        mSearchBoxView = hubToolbarView.findViewById(R.id.search_box);

        Button hubActionButton = hubToolbarView.findViewById(R.id.toolbar_action_button);
        mActionButtonCoordinator =
                new HubActionButtonCoordinator(
                        hubActionButton, hubToolbarView, paneManager, hubColorMixer);

        mModel =
                new PropertyModel.Builder(HubToolbarProperties.ALL_KEYS)
                        .with(COLOR_MIXER, hubColorMixer)
                        .build();
        PropertyModelChangeProcessor.create(mModel, hubToolbarView, HubToolbarViewBinder::bind);
        mMediator =
                new HubToolbarMediator(
                        activity,
                        mModel,
                        paneManager,
                        tracker,
                        searchActivityClient,
                        profileProvider,
                        exitHubRunnable,
                        paneTransitionProgressSupplier);

        // Set up bottom toolbar visibility observer
        mBottomToolbarVisibilitySupplier.addSyncObserverAndPostIfNonNull(
                mBottomToolbarVisibilityObserver);

        mMenuButton = hubToolbarView.findViewById(R.id.menu_button_wrapper);
        ImageButton imageButton = mMenuButton.getImageButton();
        imageButton.setContentDescription(
                activity.getString(R.string.accessibility_tab_switcher_toolbar_btn_menu));
        menuButtonCoordinator.setMenuButton(mMenuButton);

        ImageButton closeButton = hubToolbarView.findViewById(R.id.toolbar_close_button);
        if (closeButton != null) {
            closeButton.setOnClickListener(v -> exitHubRunnable.run());
        }

        mIsAnimatingSupplier.addSyncObserver(mIsAnimatingObserver);
    }

    private void tryToTriggerAddToGroupIph(boolean isAnimating) {
        if (isAnimating) {
            return;
        }
        mUserEducationHelper.requestShowIph(
                new IphCommandBuilder(
                                mMenuButton.getResources(),
                                FeatureConstants.TAB_SWITCHER_ADD_TO_GROUP,
                                R.string.tab_switcher_add_to_group_iph,
                                R.string.tab_switcher_add_to_group_iph)
                        .setAnchorView(mMenuButton)
                        .setHighlightParams(new HighlightParams(HighlightShape.CIRCLE))
                        .setOnShowCallback(
                                () ->
                                        mMenuButtonCoordinator.highlightMenuItemOnShow(
                                                R.id.new_tab_group_menu_id))
                        .build());
        mIsAnimatingSupplier.removeObserver(mIsAnimatingObserver);
    }

    private void onBottomToolbarVisibilityChange(boolean isVisible) {
        mActionButtonCoordinator.onActionButtonVisibilityChange(!isVisible);
    }

    /** Returns the button view for a given pane if present. */
    public @Nullable View getPaneButton(@PaneId int paneId) {
        return mMediator.getButton(paneId);
    }

    /** Set the scroll position and offset of the pane switcher. */
    public void setPaneSwitcherScrollPosition(int position, float positionOffset) {
        mHubToolbarView.setPaneSwitcherScrollPosition(position, positionOffset);
    }

    /**
     * Blocks or unblocks tab selection callbacks during active swipe-to-switch gestures to prevent
     * intermediate scroll position changes or simultaneous taps from firing extra pane selection
     * events while a gesture is active.
     */
    public void setBlockTabSelectionCallback(boolean block) {
        mHubToolbarView.setBlockTabSelectionCallback(block);
    }

    /** Returns whether the search box view is currently visible. */
    public boolean isSearchBoxVisible() {
        return mSearchBoxView.getVisibility() == View.VISIBLE;
    }

    /**
     * Launches Hub search via keyboard shortcut if currently allowed.
     *
     * @return Whether Hub search was launched.
     */
    boolean openSearchFromKeyboardShortcut() {
        return mMediator.openSearch(/* fromKeyboardShortcut= */ true);
    }

    /** Cleans up observers and resources. */
    public void destroy() {
        mHubToolbarView.destroy();
        mModel.set(COLOR_MIXER, null);
        mMediator.destroy();
        mIsAnimatingSupplier.removeObserver(mIsAnimatingObserver);
        mBottomToolbarVisibilitySupplier.removeObserver(mBottomToolbarVisibilityObserver);
        mActionButtonCoordinator.destroy();
        mMenuButtonCoordinator.setMenuButton(null);
    }
}
