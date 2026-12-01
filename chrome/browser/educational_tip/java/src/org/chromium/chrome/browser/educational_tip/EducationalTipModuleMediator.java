// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.educational_tip;

import static org.chromium.build.NullUtil.assumeNonNull;

import android.os.Handler;
import android.os.Looper;

import org.chromium.base.CallbackController;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.feature_engagement.TrackerFactory;
import org.chromium.chrome.browser.magic_stack.ModuleDelegate;
import org.chromium.chrome.browser.magic_stack.ModuleDelegate.ModuleType;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.setup_list.SetupListCompletable;
import org.chromium.chrome.browser.setup_list.SetupListManager;
import org.chromium.chrome.browser.setup_list.SetupListModuleUtils;
import org.chromium.chrome.browser.ui.default_browser_promo.DefaultBrowserPromoUtils;
import org.chromium.chrome.browser.ui.default_browser_promo.DefaultBrowserPromoUtils.DefaultBrowserPromoTriggerStateListener;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetObserver;
import org.chromium.components.feature_engagement.FeatureConstants;
import org.chromium.components.feature_engagement.FeatureProperties;
import org.chromium.components.feature_engagement.Tracker;
import org.chromium.components.feature_engagement.UiFormat;
import org.chromium.ui.modelutil.PropertyModel;

import java.util.Objects;

/** Mediator for the educational tip module. */
@NullMarked
public class EducationalTipModuleMediator {
    private static final FeatureProperties MAGIC_STACK_FEATURE_PROPERTIES =
            new FeatureProperties(UiFormat.MAGIC_STACK);

    private final EducationTipModuleActionDelegate mActionDelegate;
    private @ModuleType int mModuleType;
    private final PropertyModel mModel;
    private final ModuleDelegate mModuleDelegate;
    private final CallbackController mCallbackController;
    private final Handler mHandler = new Handler(Looper.getMainLooper());
    private final BottomSheetObserver mBottomSheetObserver;

    private @Nullable EducationalTipCardProvider mEducationalTipCardProvider;
    private final DefaultBrowserPromoTriggerStateListener mDefaultBrowserPromoTriggerStateListener;
    private final Tracker mTracker;
    private boolean mIsNtpThemePromoShowing;
    private boolean mIsDefaultBrowserPromoIphShowing;

    EducationalTipModuleMediator(
            @ModuleType int moduleType,
            PropertyModel model,
            ModuleDelegate moduleDelegate,
            EducationTipModuleActionDelegate actionDelegate,
            Profile profile) {
        mModuleType = moduleType;
        mModel = model;
        mModuleDelegate = moduleDelegate;
        mActionDelegate = actionDelegate;
        mTracker = TrackerFactory.getTrackerForProfile(profile);
        mDefaultBrowserPromoTriggerStateListener = this::removeModule;

        mBottomSheetObserver =
                EducationalTipModuleUtils.createBottomSheetObserver(this::updateModule);
        mActionDelegate.getBottomSheetController().addObserver(mBottomSheetObserver);

        mCallbackController = new CallbackController();
    }

    /** Show the educational tip module. */
    void showModule() {
        if (mModuleType == ModuleType.DEFAULT_BROWSER_PROMO) {
            DefaultBrowserPromoUtils.getInstance()
                    .addListener(mDefaultBrowserPromoTriggerStateListener);
        } else if (mModuleType == ModuleType.NTP_THEME_PROMO) {
            if (!mTracker.isInitialized()) {
                mTracker.addOnInitializedCallback(
                        mCallbackController.makeCancelable(this::onTrackerInitializedForNtpTheme));
                return;
            }

            if (!mTracker.wouldTriggerHelpUi(
                    FeatureConstants.NEW_TAB_PAGE_THEME_CUSTOMIZATION_MAGIC_STACK_FEATURE,
                    MAGIC_STACK_FEATURE_PROPERTIES)) {
                mModuleDelegate.onDataFetchFailed(mModuleType);
                return;
            }
        }

        showModuleInternal();
    }

    /**
     * Completes showing the NTP theme promo module once the Feature Engagement Tracker finishes
     * initializing, or reports data fetch failure if the promo should not trigger.
     */
    private void onTrackerInitializedForNtpTheme(boolean success) {
        if (!success
                || !mTracker.wouldTriggerHelpUi(
                        FeatureConstants.NEW_TAB_PAGE_THEME_CUSTOMIZATION_MAGIC_STACK_FEATURE,
                        MAGIC_STACK_FEATURE_PROPERTIES)) {
            mModuleDelegate.onDataFetchFailed(mModuleType);
            return;
        }

        showModuleInternal();
    }

    /** Creates the card provider, populates the model, and notifies that module data is ready. */
    private void showModuleInternal() {
        Runnable removeModuleCallback = () -> mModuleDelegate.removeModule(mModuleType);

        if (mModuleType == ModuleType.HISTORY_SYNC_PROMO
                && SetupListModuleUtils.isSetupListModule(ModuleType.HISTORY_SYNC_PROMO)) {
            removeModuleCallback = this::updateModule;
        }

        mEducationalTipCardProvider =
                EducationalTipCardProviderFactory.createInstance(
                        mModuleType,
                        this::onCardClicked,
                        mCallbackController,
                        mActionDelegate,
                        removeModuleCallback);
        assumeNonNull(mEducationalTipCardProvider);

        mModel.set(
                EducationalTipModuleProperties.MODULE_CONTENT_TITLE_STRING,
                mEducationalTipCardProvider.getCardTitle());
        mModel.set(
                EducationalTipModuleProperties.MODULE_CONTENT_DESCRIPTION_STRING,
                mEducationalTipCardProvider.getCardDescription());
        mModel.set(
                EducationalTipModuleProperties.MODULE_BUTTON_STRING,
                mEducationalTipCardProvider.getCardButtonText());

        // SetupListCompletable.getCompletionState() internally checks if the module is part of the
        // Setup List and returns the appropriate icon and completion status. For non-Setup List
        // modules, it defaults to the provider's image and isCompleted = false.
        SetupListCompletable.CompletionState completionState =
                SetupListCompletable.getCompletionState(
                        Objects.requireNonNull(mEducationalTipCardProvider), mModuleType);
        if (completionState == null) {
            mModel.set(
                    EducationalTipModuleProperties.MODULE_CONTENT_IMAGE,
                    mEducationalTipCardProvider.getCardImage());
        } else {
            mModel.set(EducationalTipModuleProperties.MARK_COMPLETED, completionState.isCompleted);
            mModel.set(
                    EducationalTipModuleProperties.MODULE_CONTENT_IMAGE, completionState.iconRes);
        }
        mModel.set(
                EducationalTipModuleProperties.MODULE_BUTTON_ON_CLICK_LISTENER,
                _ -> {
                    if (mEducationalTipCardProvider == null) return;
                    mEducationalTipCardProvider.onCardClicked();
                });
        mModel.set(
                EducationalTipModuleProperties.USE_TRANSPARENT_ICON_BACKGROUND,
                mEducationalTipCardProvider.useTransparentIconBackground());

        mModuleDelegate.onDataReady(mModuleType, mModel);
    }

    /** Called when the educational tip module is visible to users on the magic stack. */
    void onViewCreated() {
        if (mEducationalTipCardProvider != null) {
            mEducationalTipCardProvider.onViewCreated();
        }

        if (mModuleType == ModuleType.DEFAULT_BROWSER_PROMO) {
            if (mTracker.isInitialized()) {
                if (maybeTriggerDefaultBrowserPromoIph()) {
                    notifyDefaultBrowserPromoVisible();
                }
            } else {
                notifyDefaultBrowserPromoVisible();
                mTracker.addOnInitializedCallback(
                        mCallbackController.makeCancelable(
                                this::onTrackerInitializedForDefaultBrowserPromo));
            }
        } else if (mModuleType == ModuleType.NTP_THEME_PROMO) {
            recordNtpThemePromoShown();
        }

        if (SetupListModuleUtils.isSetupListModule(mModuleType)) {
            SetupListModuleUtils.recordSetupListImpression();
            SetupListModuleUtils.recordSetupListItemImpression(
                    mModuleType, SetupListModuleUtils.isModuleCompleted(mModuleType));
        }
    }

    @ModuleType
    int getModuleType() {
        return mModuleType;
    }

    /**
     * Updates the module's data if necessary. For Setup List modules, this orchestrates the
     * completion animation.
     */
    void updateModule() {
        Profile profile = mActionDelegate.getProfileSupplier().get();
        if (profile == null) return;

        SetupListManager.getInstance().maybePrimeCompletionStatus(profile.getOriginalProfile());

        if (!SetupListModuleUtils.isModuleAwaitingCompletionAnimation(mModuleType)) return;

        mModel.set(EducationalTipModuleProperties.MARK_COMPLETED, true);
        if (mEducationalTipCardProvider instanceof SetupListCompletable completable) {
            mModel.set(
                    EducationalTipModuleProperties.MODULE_CONTENT_COMPLETED_IMAGE,
                    completable.getCardImageCompletedResId());
        }

        // Wait for transition and delay, then refresh the Magic Stack.
        mHandler.postDelayed(
                mCallbackController.makeCancelable(
                        () -> {
                            SetupListModuleUtils.finishCompletionAnimation(mModuleType);
                            mModuleDelegate.refreshModules();
                        }),
                SetupListManager.STRIKETHROUGH_DURATION_MS + SetupListManager.HIDE_DURATION_MS);
    }

    void destroy() {
        if (mIsNtpThemePromoShowing) {
            mTracker.dismissed(
                    FeatureConstants.NEW_TAB_PAGE_THEME_CUSTOMIZATION_MAGIC_STACK_FEATURE);
            mIsNtpThemePromoShowing = false;
        }
        if (mIsDefaultBrowserPromoIphShowing) {
            mTracker.dismissed(FeatureConstants.DEFAULT_BROWSER_PROMO_MAGIC_STACK);
            mIsDefaultBrowserPromoIphShowing = false;
        }
        mActionDelegate.getBottomSheetController().removeObserver(mBottomSheetObserver);
        removeDefaultBrowserPromoTriggerStateListener();
        if (mEducationalTipCardProvider != null) {
            mEducationalTipCardProvider.destroy();
            mEducationalTipCardProvider = null;
        }
        mCallbackController.destroy();
    }

    /**
     * Triggered when the user has viewed the default browser promo from another location, removing
     * the educational tip module from the magic stack.
     */
    private void removeModule() {
        mModuleDelegate.removeModule(mModuleType);
        removeDefaultBrowserPromoTriggerStateListener();
    }

    /**
     * Removes the {@link DefaultBrowserPromoTriggerStateListener} from the listener list in {@link
     * DefaultBrowserPromoUtils}.
     */
    private void removeDefaultBrowserPromoTriggerStateListener() {
        DefaultBrowserPromoUtils.getInstance()
                .removeListener(mDefaultBrowserPromoTriggerStateListener);
    }

    /** Called when user clicks the card. */
    private void onCardClicked() {
        mModuleDelegate.onModuleClicked(mModuleType);

        if (SetupListModuleUtils.isSetupListModule(mModuleType)) {
            // Considered complete if the user clicks on the promo
            SetupListModuleUtils.setModuleCompleted(mModuleType, /* silent= */ false);

            SetupListModuleUtils.recordSetupListClick();
            SetupListModuleUtils.recordSetupListItemClick(mModuleType);
        }
    }

    /** Notifies that the default browser promo is visible. */
    private void notifyDefaultBrowserPromoVisible() {
        DefaultBrowserPromoUtils defaultBrowserPromoUtils = DefaultBrowserPromoUtils.getInstance();
        defaultBrowserPromoUtils.removeListener(mDefaultBrowserPromoTriggerStateListener);
        defaultBrowserPromoUtils.notifyDefaultBrowserPromoVisible();
    }

    /**
     * Records in the Feature Engagement Tracker that the NTP theme promo card was shown, or removes
     * the module if it should not trigger.
     */
    private void recordNtpThemePromoShown() {
        if (mIsNtpThemePromoShowing) return;

        if (mTracker.shouldTriggerHelpUi(
                FeatureConstants.NEW_TAB_PAGE_THEME_CUSTOMIZATION_MAGIC_STACK_FEATURE,
                MAGIC_STACK_FEATURE_PROPERTIES)) {
            mIsNtpThemePromoShowing = true;
        } else {
            mHandler.post(
                    mCallbackController.makeCancelable(
                            () -> mModuleDelegate.removeModule(mModuleType)));
        }
    }

    /**
     * Records the default browser promo trigger once the Feature Engagement Tracker initializes.
     */
    private void onTrackerInitializedForDefaultBrowserPromo(boolean success) {
        if (!success) return;

        maybeTriggerDefaultBrowserPromoIph();
    }

    /**
     * Triggers the default browser Magic Stack IPH. Tracks when it is showing so {@link #destroy()}
     * dismisses it.
     */
    private boolean maybeTriggerDefaultBrowserPromoIph() {
        if (mIsDefaultBrowserPromoIphShowing
                || !mTracker.shouldTriggerHelpUi(
                        FeatureConstants.DEFAULT_BROWSER_PROMO_MAGIC_STACK)) {
            return false;
        }

        mIsDefaultBrowserPromoIphShowing = true;
        return true;
    }

    DefaultBrowserPromoTriggerStateListener getDefaultBrowserPromoTriggerStateListenerForTesting() {
        return mDefaultBrowserPromoTriggerStateListener;
    }

    @Nullable EducationalTipCardProvider getCardProviderForTesting() {
        return mEducationalTipCardProvider;
    }

    void setModuleTypeForTesting(@ModuleType int moduleType) {
        mModuleType = moduleType;
    }
}
