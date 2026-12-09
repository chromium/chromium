// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tasks.tab_management;

import static org.chromium.build.NullUtil.assumeNonNull;
import static org.chromium.chrome.browser.tasks.tab_management.TabGroupListProperties.ENABLE_CONTAINMENT;
import static org.chromium.chrome.browser.tasks.tab_management.TabGroupListProperties.ON_IS_SCROLLED_CHANGED;

import android.content.Context;
import android.view.View;

import androidx.annotation.IntDef;
import androidx.core.util.Consumer;

import org.chromium.base.supplier.MonotonicObservableSupplier;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.collaboration.CollaborationServiceFactory;
import org.chromium.chrome.browser.collaboration.messaging.MessagingBackendServiceFactory;
import org.chromium.chrome.browser.data_sharing.DataSharingServiceFactory;
import org.chromium.chrome.browser.data_sharing.DataSharingTabManager;
import org.chromium.chrome.browser.hub.PaneManager;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileProvider;
import org.chromium.chrome.browser.sync.SyncServiceFactory;
import org.chromium.chrome.browser.tab.TabFavicon;
import org.chromium.chrome.browser.tab_group_sync.TabGroupSyncFeatures;
import org.chromium.chrome.browser.tab_group_sync.TabGroupSyncServiceFactory;
import org.chromium.chrome.browser.tab_ui.ActionConfirmationManager;
import org.chromium.chrome.browser.tab_ui.TabListFaviconProvider;
import org.chromium.chrome.browser.tab_ui.TabListMode;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.ui.edge_to_edge.EdgeToEdgeController;
import org.chromium.chrome.tab_ui.R;
import org.chromium.components.collaboration.CollaborationService;
import org.chromium.components.collaboration.messaging.MessagingBackendService;
import org.chromium.components.data_sharing.DataSharingService;
import org.chromium.components.sync.SyncService;
import org.chromium.components.tab_group_sync.TabGroupSyncService;
import org.chromium.components.tab_group_sync.TabGroupUiActionHandler;
import org.chromium.ui.modaldialog.ModalDialogManager;
import org.chromium.ui.modelutil.MVCListAdapter.ModelList;
import org.chromium.ui.modelutil.PropertyModel;

import java.lang.annotation.Retention;
import java.lang.annotation.RetentionPolicy;

/** Orchestrates the displaying of a list of interactable tab groups. */
@NullMarked
public class TabGroupListCoordinator {
    @IntDef({RowType.TAB_GROUP, RowType.TAB_GROUP_REMOVED, RowType.VERSION_OUT_OF_DATE})
    @Retention(RetentionPolicy.SOURCE)
    public @interface RowType {
        int TAB_GROUP = 0;
        int TAB_GROUP_REMOVED = 1;
        int VERSION_OUT_OF_DATE = 2;
    }

    private final TabGroupListViewCoordinator mViewCoordinator;
    private final TabListFaviconProvider mTabListFaviconProvider;

    private final TabGroupListMediator mTabGroupListMediator;

    /**
     * @param context Used to load resources and views.
     * @param tabModel Used to interact with local tab model and groups.
     * @param profileProvider Used to fetch keyed service.
     * @param paneManager Used to switch to show detailed tab group UI.
     * @param tabGroupUiActionHandler Used to open hidden tab groups.
     * @param modalDialogManager Used to show confirmation dialogs.
     * @param onIsScrolledChanged To be invoked whenever the scrolled state changes.
     * @param edgeToEdgeSupplier Supplier to the {@link EdgeToEdgeController} instance.
     * @param dataSharingTabManager The {@link DataSharingTabManager} to start collaboration flows.
     */
    public TabGroupListCoordinator(
            Context context,
            TabModel tabModel,
            ProfileProvider profileProvider,
            PaneManager paneManager,
            TabGroupUiActionHandler tabGroupUiActionHandler,
            ModalDialogManager modalDialogManager,
            Consumer<Boolean> onIsScrolledChanged,
            MonotonicObservableSupplier<EdgeToEdgeController> edgeToEdgeSupplier,
            DataSharingTabManager dataSharingTabManager) {
        ModelList modelList = new ModelList();
        PropertyModel.Builder builder = new PropertyModel.Builder(TabGroupListProperties.ALL_KEYS);
        builder.with(ON_IS_SCROLLED_CHANGED, onIsScrolledChanged);
        builder.with(ENABLE_CONTAINMENT, true);
        PropertyModel propertyModel = builder.build();

        mViewCoordinator =
                new TabGroupListViewCoordinator(
                        context, modelList, propertyModel, edgeToEdgeSupplier);

        Profile profile = profileProvider.getOriginalProfile();
        mTabListFaviconProvider =
                new TabListFaviconProvider(
                        context,
                        TabListMode.GRID,
                        R.dimen.default_favicon_corner_radius,
                        TabFavicon::getBitmap);
        FaviconResolver faviconResolver =
                TabGroupListFaviconResolverFactory.build(context, profile, mTabListFaviconProvider);
        @Nullable TabGroupSyncService tabGroupSyncService = null;
        if (TabGroupSyncFeatures.isTabGroupSyncEnabled(profile)) {
            tabGroupSyncService = TabGroupSyncServiceFactory.getForProfile(profile);
        }

        CollaborationService collaborationService =
                CollaborationServiceFactory.getForProfile(profile);

        DataSharingService dataSharingService = DataSharingServiceFactory.getForProfile(profile);

        MessagingBackendService messagingBackendService =
                MessagingBackendServiceFactory.getForProfile(profile);

        ActionConfirmationManager actionConfirmationManager =
                new ActionConfirmationManager(profile, context, modalDialogManager);
        SyncService syncService = SyncServiceFactory.getForProfile(profile);
        assumeNonNull(syncService);

        TabGroupRemovedMessageMediator tabGroupRemovedMessageMediator =
                new TabGroupRemovedMessageMediator(context, messagingBackendService, modelList);

        @Nullable PersistentVersioningMessageMediator persistentVersioningMessageMediator =
                PersistentVersioningMessageMediator.build(
                        context, profile, modelList, modalDialogManager);

        mTabGroupListMediator =
                new TabGroupListMediator(
                        context,
                        modelList,
                        propertyModel,
                        tabModel,
                        faviconResolver,
                        tabGroupSyncService,
                        dataSharingService,
                        collaborationService,
                        messagingBackendService,
                        paneManager,
                        tabGroupUiActionHandler,
                        actionConfirmationManager,
                        syncService,
                        /* enableContainment= */ true,
                        dataSharingTabManager,
                        tabGroupRemovedMessageMediator,
                        persistentVersioningMessageMediator);
    }

    /** Returns the root view of this component, allowing the parent to anchor in the hierarchy. */
    public View getView() {
        return mViewCoordinator.getView();
    }

    /** Permanently cleans up this component. */
    public void destroy() {
        mTabGroupListMediator.destroy();
        mViewCoordinator.destroy();
        mTabListFaviconProvider.destroy();
    }
}
