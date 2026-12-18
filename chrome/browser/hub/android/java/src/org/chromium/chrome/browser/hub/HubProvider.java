// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.hub;

import static org.chromium.build.NullUtil.assumeNonNull;

import android.app.Activity;

import org.chromium.base.Callback;
import org.chromium.base.CallbackController;
import org.chromium.base.supplier.LazyOneshotSupplier;
import org.chromium.base.supplier.MonotonicObservableSupplier;
import org.chromium.base.supplier.NonNullObservableSupplier;
import org.chromium.base.supplier.NullableObservableSupplier;
import org.chromium.base.supplier.OneshotSupplier;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.back_press.BackPressManager;
import org.chromium.chrome.browser.profiles.ProfileProvider;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;
import org.chromium.chrome.browser.toolbar.menu_button.MenuButtonCoordinator;
import org.chromium.chrome.browser.ui.bottombar.BottomBarHostManager;
import org.chromium.chrome.browser.ui.edge_to_edge.EdgeToEdgeController;
import org.chromium.chrome.browser.ui.messages.snackbar.SnackbarManager;
import org.chromium.chrome.browser.ui.searchactivityutils.SearchActivityClient;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController;
import org.chromium.components.browser_ui.widget.MenuOrKeyboardActionController;

import java.util.function.Supplier;

/** Main entrypoint for providing core Hub objects to Chrome. */
@NullMarked
public class HubProvider {
    private final LazyOneshotSupplier<HubManager> mHubManagerSupplier;
    private final PaneListBuilder mPaneListBuilder;
    private final Supplier<TabModelSelector> mTabModelSelectorSupplier;
    private final Callback<Pane> mOnPaneFocused;
    private final HubShowPaneHelper mHubShowPaneHelper;

    private @Nullable CallbackController mCallbackController = new CallbackController();
    private @Nullable HubTabSwitcherMetricsRecorder mHubTabSwitcherMetricsRecorder;

    /**
     * @param profileProviderSupplier Used to fetch dependencies.
     * @param orderController The {@link PaneOrderController} for the Hub.
     * @param backPressManager The {@link BackPressManager} for the activity.
     * @param menuOrKeyboardActionController The {@link MenuOrKeyboardActionController} for the
     *     activity.
     * @param snackbarManagerSupplier The supplier of the primary {@link SnackbarManager} for the
     *     activity.
     * @param tabModelSelectorSupplier The supplier of the {@link TabModelSelector}.
     * @param menuButtonCoordinatorSupplier A supplier for the root component for the app menu.
     * @param edgeToEdgeSupplier A supplier for the {@link EdgeToEdgeController}.
     * @param searchActivityClient A client for the search activity, used to launch search.
     * @param xrSpaceModeObservableSupplier Supplies current XR space mode status. True for XR full
     *     space mode, false otherwise.
     * @param defaultPaneId The default pane's Id.
     */
    public HubProvider(
            Activity activity,
            OneshotSupplier<ProfileProvider> profileProviderSupplier,
            PaneOrderController orderController,
            BackPressManager backPressManager,
            MenuOrKeyboardActionController menuOrKeyboardActionController,
            Supplier<SnackbarManager> snackbarManagerSupplier,
            Supplier<@Nullable BottomSheetController> bottomSheetControllerSupplier,
            @Nullable BottomBarHostManager bottomBarHostManager,
            Supplier<TabModelSelector> tabModelSelectorSupplier,
            Supplier<@Nullable MenuButtonCoordinator> menuButtonCoordinatorSupplier,
            MonotonicObservableSupplier<EdgeToEdgeController> edgeToEdgeSupplier,
            SearchActivityClient searchActivityClient,
            NonNullObservableSupplier<Boolean> xrSpaceModeObservableSupplier,
            @PaneId int defaultPaneId) {
        mPaneListBuilder = new PaneListBuilder(orderController);
        mTabModelSelectorSupplier = tabModelSelectorSupplier;
        mHubShowPaneHelper = new HubShowPaneHelper(defaultPaneId);
        mOnPaneFocused =
                pane -> {
                    boolean isIncognito = pane.getPaneId() == PaneId.INCOGNITO_TAB_SWITCHER;
                    TabModelSelector selector = tabModelSelectorSupplier.get();
                    if (selector.isIncognitoSelected() == isIncognito) return;

                    selector.commitAllTabClosures();
                    selector.selectModel(isIncognito);
                };
        mHubManagerSupplier =
                LazyOneshotSupplier.fromSupplier(
                        () -> {
                            assert tabModelSelectorSupplier.get() != null;
                            NullableObservableSupplier<Tab> tabSupplier =
                                    tabModelSelectorSupplier.get().getCurrentTabSupplier();
                            MenuButtonCoordinator menuButtonCoordinator =
                                    menuButtonCoordinatorSupplier.get();
                            assert menuButtonCoordinator != null;

                            SnackbarManager snackbarManager = snackbarManagerSupplier.get();
                            assert snackbarManager != null;
                            BottomSheetController bottomSheetController =
                                    bottomSheetControllerSupplier.get();
                            assert bottomSheetController != null;
                            HubManager hubManager =
                                    HubManagerFactory.createHubManager(
                                            activity,
                                            profileProviderSupplier,
                                            mPaneListBuilder,
                                            backPressManager,
                                            menuOrKeyboardActionController,
                                            snackbarManager,
                                            bottomSheetController,
                                            bottomBarHostManager,
                                            tabSupplier,
                                            menuButtonCoordinator,
                                            mHubShowPaneHelper,
                                            edgeToEdgeSupplier,
                                            searchActivityClient,
                                            xrSpaceModeObservableSupplier,
                                            defaultPaneId);
                            hubManager
                                    .getPaneManager()
                                    .getFocusedPaneSupplier()
                                    .addSyncObserver(mOnPaneFocused);
                            return hubManager;
                        });
        assumeNonNull(mCallbackController);
        mHubManagerSupplier.onAvailable(
                mCallbackController.makeCancelable(this::onHubManagerAvailable));
    }

    /** Destroys the {@link HubManager} it cannot be used again. */
    public void destroy() {
        if (mCallbackController != null) {
            mCallbackController.destroy();
            mCallbackController = null;
        }

        if (mHubTabSwitcherMetricsRecorder != null) {
            mHubTabSwitcherMetricsRecorder.destroy();
            mHubTabSwitcherMetricsRecorder = null;
        }

        if (mHubManagerSupplier.hasValue()) {
            HubManager hubManager = assumeNonNull(mHubManagerSupplier.get());
            hubManager.getPaneManager().getFocusedPaneSupplier().removeObserver(mOnPaneFocused);
            hubManager.destroy();
        }
    }

    /** Returns the lazy supplier for {@link HubManager}. */
    public LazyOneshotSupplier<HubManager> getHubManagerSupplier() {
        return mHubManagerSupplier;
    }

    /**
     * Returns the {@link PaneListBuilder} for registering Hub {@link Pane}s. Registering a pane
     * throws an {@link IllegalStateException} once {@code #get()} is invoked on the result of
     * {@link #getHubManagerSupplier()}.
     */
    public PaneListBuilder getPaneListBuilder() {
        return mPaneListBuilder;
    }

    /**
     * Returns the {@link HubShowPaneHelper} used to select a pane to before opening the {@link
     * HubLayout}.
     */
    public HubShowPaneHelper getHubShowPaneHelper() {
        return mHubShowPaneHelper;
    }

    private void onHubManagerAvailable(HubManager hubManager) {
        var focusedPaneSupplier = hubManager.getPaneManager().getFocusedPaneSupplier();
        mHubTabSwitcherMetricsRecorder =
                new HubTabSwitcherMetricsRecorder(
                        mTabModelSelectorSupplier.get(),
                        hubManager.getHubVisibilitySupplier(),
                        focusedPaneSupplier);
    }
}
