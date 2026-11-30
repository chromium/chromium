// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tasks.tab_management;

import static org.chromium.build.NullUtil.assumeNonNull;

import android.content.Context;

import org.chromium.base.Token;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.hub.PaneId;
import org.chromium.chrome.browser.hub.PaneManager;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabLaunchType;
import org.chromium.chrome.browser.tabmodel.TabCreator;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.tasks.tab_management.TabGroupCreationDialogManager.TabGroupCreationDialogManagerFactory;
import org.chromium.chrome.browser.url_constants.UrlConstantResolver;
import org.chromium.chrome.browser.url_constants.UrlConstantResolverFactory;
import org.chromium.components.tab_groups.TabGroupId;
import org.chromium.content_public.browser.LoadUrlParams;
import org.chromium.ui.modaldialog.ModalDialogManager;

import java.util.function.Supplier;

/** Handles the flow of creating a new tab group through the UI. */
@NullMarked
class TabGroupCreationUiDelegate {
    private final Context mContext;
    private final Supplier<@Nullable ModalDialogManager> mModalDialogManagerSupplier;
    private final Supplier<@Nullable PaneManager> mPaneManagerSupplier;
    private final Supplier<@Nullable TabModel> mTabModelSupplier;
    private final TabGroupCreationDialogManagerFactory mFactory;

    /**
     * @param context The context for this UI flow.
     * @param modalDialogManagerSupplier Supplies the {@link ModalDialogManager}.
     * @param paneManagerSupplier Supplies the {@link PaneManager}.
     * @param tabModelSupplier Supplies the tab model used to create tab groups.
     * @param factory Used to create an instance of {@link TabGroupCreationDialogManager}
     */
    TabGroupCreationUiDelegate(
            Context context,
            Supplier<@Nullable ModalDialogManager> modalDialogManagerSupplier,
            Supplier<@Nullable PaneManager> paneManagerSupplier,
            Supplier<@Nullable TabModel> tabModelSupplier,
            TabGroupCreationDialogManagerFactory factory) {
        mContext = context;
        mModalDialogManagerSupplier = modalDialogManagerSupplier;
        mPaneManagerSupplier = paneManagerSupplier;
        mTabModelSupplier = tabModelSupplier;
        mFactory = factory;
    }

    /**
     * Creates a new tab group containing a newly created tab and starts a UI flow. This assumes
     * that the Hub is currently visible.
     *
     * <p>The UI flow is as follows:
     *
     * <ul>
     *   <li>A new tab is created in the background.
     *   <li>A tab group is created containing the new tab.
     *   <li>If successful, a {@link TabGroupCreationDialogManager} is shown to name the group.
     *   <li>On completion of the dialog, the Hub is focused on the Tab Switcher pane.
     *   <li>The Tab Switcher pane then opens the tab group UI for the newly created group.
     * </ul>
     */
    public void newTabGroupFlow() {
        TabModel tabModel = mTabModelSupplier.get();
        assumeNonNull(tabModel);
        TabCreator tabCreator = tabModel.getTabCreator();

        Profile profile = tabModel.getProfile();
        UrlConstantResolver urlConstantResolver = UrlConstantResolverFactory.getForProfile(profile);

        @Nullable Tab tab =
                tabCreator.createNewTab(
                        new LoadUrlParams(urlConstantResolver.getNtpUrl()),
                        TabLaunchType.FROM_LONGPRESS_BACKGROUND,
                        null);
        if (tab != null) {
            tabModel.createSingleTabGroup(tab);
            @Nullable ModalDialogManager modalDialogManager = mModalDialogManagerSupplier.get();
            @Nullable Token tabGroupId = TabGroupId.toOptionalToken(tab.getTabGroupId());
            if (tabGroupId != null && modalDialogManager != null) {
                mFactory.create(mContext, modalDialogManager, () -> openTabGroupUi(tab))
                        .showDialog(tabGroupId, tabModel);
            }
        }
    }

    private void openTabGroupUi(Tab tab) {
        @Nullable PaneManager paneManager = mPaneManagerSupplier.get();
        @Nullable Token groupId = TabGroupId.toOptionalToken(tab.getTabGroupId());

        TabModel tabModel = assumeNonNull(mTabModelSupplier.get());
        @PaneId
        int tabSwitcher =
                tabModel.isIncognitoBranded() ? PaneId.INCOGNITO_TAB_SWITCHER : PaneId.TAB_SWITCHER;

        if (paneManager != null && groupId != null && paneManager.focusPane(tabSwitcher)) {
            @Nullable TabSwitcherPaneBase tabSwitcherPaneBase =
                    (TabSwitcherPaneBase) paneManager.getPaneForId(tabSwitcher);
            if (tabSwitcherPaneBase != null) {
                tabSwitcherPaneBase.requestOpenTabGroupDialog(groupId);
            }
        }
    }
}
