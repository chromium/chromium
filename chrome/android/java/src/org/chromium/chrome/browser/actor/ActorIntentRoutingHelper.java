// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.actor;

import android.app.Activity;

import org.chromium.base.Callback;
import org.chromium.base.lifetime.Destroyable;
import org.chromium.base.supplier.OneshotSupplier;
import org.chromium.base.task.PostTask;
import org.chromium.base.task.TaskTraits;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.actor.background_tabs.ActorTabStateHelper;
import org.chromium.chrome.browser.actor.foreground_service.ActorForegroundServiceController;
import org.chromium.chrome.browser.app.tabmodel.ArchivedTabModelOrchestrator;
import org.chromium.chrome.browser.app.tabmodel.ArchivedTabModelOrchestrator.LeaseReason;
import org.chromium.chrome.browser.glic.GlicKeyedService;
import org.chromium.chrome.browser.layouts.LayoutManager;
import org.chromium.chrome.browser.layouts.LayoutType;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileProvider;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabArchiveSettings;
import org.chromium.chrome.browser.tab.TabArchiver;
import org.chromium.chrome.browser.tab.TabLaunchType;
import org.chromium.chrome.browser.tabmodel.TabCreator;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;
import org.chromium.chrome.browser.tabmodel.TabModelUtils;
import org.chromium.chrome.browser.url_constants.UrlConstantResolverFactory;
import org.chromium.components.embedder_support.util.UrlConstants;

import java.util.Collections;
import java.util.function.BooleanSupplier;

/** Coordinates tab selection, archived-tab rescue, and fallback routing for Actor/Glic intents. */
@NullMarked
public final class ActorIntentRoutingHelper {
    private ActorIntentRoutingHelper() {}

    /**
     * Listens for {@code tabIdToBringToFront} to be added to {@code tabModelSelector}, attempts
     * archived-tab rescue if not found, and falls back to {@code fallbackRunnable} before invoking
     * Glic.
     */
    public static void coordinateActorTabSelectionAndRescue(
            Activity activity,
            BooleanSupplier isFinishingOrDestroyed,
            TabModelSelector tabModelSelector,
            @Nullable LayoutManager layoutManager,
            OneshotSupplier<ProfileProvider> profileProviderSupplier,
            Profile profile,
            int tabIdToBringToFront,
            @Nullable String glicConversationId,
            @ActorForegroundServiceController.ActorRoutingSource int routingSource,
            TabCreator regularTabCreator,
            Runnable fallbackRunnable) {
        ActorTabStateHelper.listenAndSelectTabOnAdded(
                tabModelSelector,
                layoutManager,
                tabIdToBringToFront,
                selectedTab -> {
                    if (isFinishingOrDestroyed.getAsBoolean()) return;
                    if (selectedTab != null) {
                        GlicKeyedService.maybeInvokeGlic(
                                activity,
                                tabModelSelector,
                                profileProviderSupplier,
                                selectedTab,
                                glicConversationId);
                        return;
                    }
                    maybeRescueArchivedTab(
                            isFinishingOrDestroyed,
                            tabModelSelector,
                            regularTabCreator,
                            profile,
                            tabIdToBringToFront,
                            rescued -> {
                                Tab rescuedTab =
                                        rescued
                                                ? ActorTabStateHelper.selectTabAndShow(
                                                        tabModelSelector,
                                                        layoutManager,
                                                        tabIdToBringToFront)
                                                : null;
                                if (rescuedTab != null) {
                                    GlicKeyedService.maybeInvokeGlic(
                                            activity,
                                            tabModelSelector,
                                            profileProviderSupplier,
                                            rescuedTab,
                                            glicConversationId);
                                } else {
                                    fallbackRunnable.run();
                                }
                            });
                },
                routingSource);
    }

    /**
     * Selects an existing regular tab (or creates a single NTP if none exists), ensures the
     * browsing layout is visible, and invokes Glic.
     */
    public static void selectFallbackRegularTabAndInvokeGlic(
            Activity activity,
            TabModelSelector tabModelSelector,
            @Nullable LayoutManager layoutManager,
            OneshotSupplier<ProfileProvider> profileProviderSupplier,
            TabCreator regularTabCreator,
            @Nullable String glicConversationId) {
        TabModel regularModel = tabModelSelector.getModel(/* incognito= */ false);
        Tab fallbackTab = TabModelUtils.getCurrentTab(regularModel);
        if (fallbackTab == null || fallbackTab.isClosing() || fallbackTab.isDestroyed()) {
            fallbackTab = null;
            for (int i = 0; i < regularModel.getCount(); i++) {
                Tab candidate = regularModel.getTabAt(i);
                if (candidate != null && !candidate.isClosing() && !candidate.isDestroyed()) {
                    TabModelUtils.setIndex(regularModel, i);
                    fallbackTab = candidate;
                    break;
                }
            }
        }
        if (fallbackTab == null) {
            Profile regularProfile = regularModel.getProfile();
            String ntpUrl =
                    regularProfile != null
                            ? UrlConstantResolverFactory.getForProfile(regularProfile).getNtpUrl()
                            : UrlConstants.NTP_URL;
            fallbackTab = regularTabCreator.launchUrl(ntpUrl, TabLaunchType.FROM_CHROME_UI);
        }
        tabModelSelector.selectModel(/* incognito= */ false);
        if (layoutManager != null && layoutManager.isLayoutVisible(LayoutType.HUB)) {
            layoutManager.showLayout(LayoutType.BROWSING, /* animate= */ false);
        }

        GlicKeyedService.maybeInvokeGlic(
                activity,
                tabModelSelector,
                profileProviderSupplier,
                fallbackTab,
                glicConversationId);
    }

    /**
     * Attempts to unarchive {@code tabIdToBringToFront} if it lives in the archived tab model and
     * notifies {@code onFinished} with whether unarchiving occurred.
     */
    public static void maybeRescueArchivedTab(
            BooleanSupplier isFinishingOrDestroyed,
            TabModelSelector tabModelSelector,
            TabCreator regularTabCreator,
            Profile profile,
            int tabIdToBringToFront,
            @Nullable Callback<Boolean> onFinished) {
        if (profile.isOffTheRecord()) {
            if (onFinished != null) onFinished.onResult(false);
            return;
        }

        Tab regularTab =
                tabModelSelector.getModel(/* incognito= */ false).getTabById(tabIdToBringToFront);
        if (regularTab != null) {
            if (onFinished != null) onFinished.onResult(false);
            return;
        }

        if (TabArchiveSettings.getInstance().getArchivedTabCountSupplier().get() <= 0) {
            if (onFinished != null) onFinished.onResult(false);
            return;
        }

        Destroyable lease =
                ArchivedTabModelOrchestrator.acquireLease(
                        profile, LeaseReason.RESCUE_ARCHIVED_TABS);
        if (lease == null) {
            if (onFinished != null) onFinished.onResult(false);
            return;
        }

        ArchivedTabModelOrchestrator archivedOrchestrator =
                ArchivedTabModelOrchestrator.getForProfile(profile);
        archivedOrchestrator.runOnTabStateInitialized(
                () -> {
                    boolean rescued = false;
                    try {
                        if (isFinishingOrDestroyed.getAsBoolean()) return;

                        TabModel archivedTabModel = archivedOrchestrator.getTabModel();
                        if (archivedTabModel == null) return;

                        Tab archivedTab = archivedTabModel.getTabById(tabIdToBringToFront);
                        if (archivedTab == null
                                || archivedTab.isClosing()
                                || archivedTab.isDestroyed()) {
                            return;
                        }

                        assert !archivedTab.isIncognito();
                        TabArchiver tabArchiver = archivedOrchestrator.getTabArchiver();
                        if (tabArchiver == null) return;

                        tabArchiver.unarchiveAndRestoreTabs(
                                regularTabCreator,
                                Collections.singletonList(archivedTab),
                                /* updateTimestamp= */ true,
                                /* areTabsBeingOpened= */ true);
                        rescued = true;
                    } finally {
                        PostTask.postTask(TaskTraits.UI_DEFAULT, lease::destroy);
                        if (onFinished != null && !isFinishingOrDestroyed.getAsBoolean()) {
                            onFinished.onResult(rescued);
                        }
                    }
                });
    }
}
