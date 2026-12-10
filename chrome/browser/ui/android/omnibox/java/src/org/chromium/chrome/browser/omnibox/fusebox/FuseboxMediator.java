// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.omnibox.fusebox;

import static org.chromium.build.NullUtil.assertNonNull;
import static org.chromium.build.NullUtil.assumeNonNull;

import android.Manifest;
import android.annotation.SuppressLint;
import android.app.Activity;
import android.content.ClipData;
import android.content.Context;
import android.content.Intent;
import android.content.pm.PackageManager;
import android.content.res.Resources;
import android.graphics.Bitmap;
import android.graphics.Bitmap.CompressFormat;
import android.graphics.Color;
import android.graphics.drawable.BitmapDrawable;
import android.net.Uri;
import android.os.Build;
import android.os.SystemClock;
import android.provider.MediaStore;
import android.text.TextUtils;
import android.view.KeyEvent;
import android.view.View;

import androidx.annotation.CheckResult;
import androidx.annotation.ColorInt;
import androidx.annotation.StringRes;
import androidx.annotation.StyleRes;
import androidx.annotation.VisibleForTesting;

import org.chromium.base.Callback;
import org.chromium.base.TimeUtils;
import org.chromium.base.supplier.MonotonicObservableSupplier;
import org.chromium.base.supplier.NonNullObservableSupplier;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.SettableNonNullObservableSupplier;
import org.chromium.base.task.AsyncTask;
import org.chromium.build.annotations.EnsuresNonNullIf;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.build.annotations.RequiresNonNull;
import org.chromium.chrome.browser.back_press.BackPressManager;
import org.chromium.chrome.browser.feature_engagement.TrackerFactory;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.omnibox.FulfillmentMode;
import org.chromium.chrome.browser.omnibox.FuseboxSessionState;
import org.chromium.chrome.browser.omnibox.R;
import org.chromium.chrome.browser.omnibox.fusebox.Fusebox.FuseboxLayoutMode;
import org.chromium.chrome.browser.omnibox.fusebox.Fusebox.FuseboxState;
import org.chromium.chrome.browser.omnibox.fusebox.Fusebox.PopupState;
import org.chromium.chrome.browser.omnibox.fusebox.FuseboxAttachmentDetailsFetcher.PendingFileAttachment;
import org.chromium.chrome.browser.omnibox.fusebox.FuseboxMetrics.AiModeActivationSource;
import org.chromium.chrome.browser.omnibox.fusebox.FuseboxMetrics.AttachmentsPopupSource;
import org.chromium.chrome.browser.omnibox.fusebox.FuseboxMetrics.DrivePermissionDeniedReason;
import org.chromium.chrome.browser.omnibox.fusebox.FuseboxMetrics.FuseboxAttachmentButtonType;
import org.chromium.chrome.browser.omnibox.fusebox.FuseboxMetrics.MobileFuseboxChipType;
import org.chromium.chrome.browser.omnibox.fusebox.FuseboxMetrics.MobileFuseboxPickerOutcome;
import org.chromium.chrome.browser.omnibox.fusebox.FuseboxMetrics.SetActiveModelSource;
import org.chromium.chrome.browser.omnibox.fusebox.FuseboxProperties.AnchoringMode;
import org.chromium.chrome.browser.omnibox.fusebox.FuseboxProperties.BackgroundStyle;
import org.chromium.chrome.browser.omnibox.fusebox.PopupButtonData.PopupButtonType;
import org.chromium.chrome.browser.omnibox.fusebox.consent.DriveConsentDialog;
import org.chromium.chrome.browser.omnibox.styles.OmniboxResourceProvider;
import org.chromium.chrome.browser.preferences.Pref;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileTokenUtils;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.utilities.TabLoadingService;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;
import org.chromium.chrome.browser.ui.messages.snackbar.Snackbar;
import org.chromium.chrome.browser.ui.messages.snackbar.SnackbarManager;
import org.chromium.chrome.browser.ui.theme.BrandedColorScheme;
import org.chromium.components.browser_ui.styles.ChromeColors;
import org.chromium.components.browser_ui.util.ChromeItemPickerExtras;
import org.chromium.components.browser_ui.util.ChromeItemPickerUtils;
import org.chromium.components.browser_ui.widget.gesture.BackPressHandler;
import org.chromium.components.browser_ui.widget.scrim.ScrimManager;
import org.chromium.components.browser_ui.widget.scrim.ScrimProperties;
import org.chromium.components.contextual_search.DisclaimerStatus;
import org.chromium.components.contextual_search.InputState;
import org.chromium.components.feature_engagement.EventConstants;
import org.chromium.components.feature_engagement.Tracker;
import org.chromium.components.omnibox.AimModelsProtoIntDef.ModelMode;
import org.chromium.components.omnibox.AutocompleteInput;
import org.chromium.components.omnibox.AutocompleteInput.AutocompleteState;
import org.chromium.components.omnibox.AutocompleteInput.DisplayState;
import org.chromium.components.omnibox.AutocompleteRequestType;
import org.chromium.components.omnibox.IconResourceIdsProtoIntDef.IconResourceIds;
import org.chromium.components.omnibox.InputSourceProtoIntDef.InputSource;
import org.chromium.components.omnibox.InputTypeProtoIntDef.InputType;
import org.chromium.components.omnibox.ModelConfigProto.ModelConfig;
import org.chromium.components.omnibox.OmniboxCapabilities;
import org.chromium.components.omnibox.OmniboxFeatures;
import org.chromium.components.omnibox.OmniboxFocusReason;
import org.chromium.components.omnibox.ToolConfigProto.ToolConfig;
import org.chromium.components.omnibox.ToolModeProtoIntDef.ToolMode;
import org.chromium.components.omnibox.ToolModeUtils;
import org.chromium.components.user_prefs.UserPrefs;
import org.chromium.ui.base.KeyNavigationUtil;
import org.chromium.ui.base.MimeTypeUtils;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.ui.modelutil.ListObservable;
import org.chromium.ui.modelutil.ListObservable.ListObserver;
import org.chromium.ui.modelutil.PropertyModel;
import org.chromium.ui.modelutil.SimpleRecyclerViewAdapter;
import org.chromium.ui.permissions.AndroidPermissionDelegate;

import java.io.ByteArrayOutputStream;
import java.util.ArrayList;
import java.util.HashSet;
import java.util.List;
import java.util.Set;
import java.util.function.BooleanSupplier;
import java.util.function.Supplier;

/** Mediator for the Fusebox component. */
@NullMarked
class FuseboxMediator implements BackPressHandler {
    private final Context mContext;
    private final WindowAndroid mWindowAndroid;
    private final AndroidPermissionDelegate mPermissionDelegate;
    private final PropertyModel mModel;
    private final MonotonicObservableSupplier<TabModelSelector> mTabModelSelectorSupplier;
    private final SettableNonNullObservableSupplier<@FuseboxState Integer> mFuseboxStateSupplier;
    private final Callback<@AutocompleteRequestType Integer> mOnAutocompleteRequestTypeChanged =
            this::onAutocompleteRequestTypeChanged;
    private final Callback<@AutocompleteState Integer> mOnAutocompleteStateChanged =
            (state) -> updateFuseboxState();
    private final Callback<@DisplayState Integer> mOnDisplayStateChanged =
            (state) -> updateFuseboxState();
    private final Callback<@FulfillmentMode Integer> mOnFulfillmentModeChanged =
            _ -> onFulfillmentModeChanged();
    private final Callback<InputState> mOnInputStateChanged = this::onInputStateChange;
    private final Callback<List<SuggestedTabInfo>> mOnSuggestedTabsChanged =
            this::reconcileSuggestedTabs;
    private final SnackbarManager mSnackbarManager;
    private final Snackbar mAttachmentLimitSnackbar;
    private final Snackbar mAttachmentUploadFailedSnackbar;
    private final ScrimManager mScrimManager;
    private final Supplier<@Nullable View> mScrimAnchorViewSupplier;
    private final SettableNonNullObservableSupplier<@PopupState Integer> mPopupStateSupplier;
    private final BackPressManager mBackPressManager;
    private final SettableNonNullObservableSupplier<Boolean> mBackPressStateSupplier =
            ObservableSuppliers.createNonNull(/* initialValue= */ false);
    private final boolean mIsDesktopPlatform;
    private final SettableNonNullObservableSupplier<Boolean> mHasAttachmentsSupplier;
    private final OmniboxResourceProvider mResourceProvider;
    private @Nullable AttachmentsSelectionController mSelectionController;

    private final NonNullObservableSupplier<Boolean> mUrlTextWrappingSupplier;
    private final Callback<Boolean> mOnTextWrappingChanged = _ -> updateFuseboxState();
    private final BooleanSupplier mIsFuseboxGuidedTourModeActiveSupplier;
    private final Callback<Boolean> mOnInteractionCompletedCallback;
    private @BrandedColorScheme int mBrandedColorScheme = BrandedColorScheme.APP_DEFAULT;
    private @Nullable Profile mProfile;
    private @Nullable AutocompleteInput mInput;
    private @Nullable NonNullObservableSupplier<@FulfillmentMode Integer> mFulfillmentModeSupplier;
    private @Nullable FuseboxAttachmentModelList mModelList;
    private @Nullable ComposeboxQueryControllerBridge mComposeboxQueryControllerBridge;
    private @Nullable FuseboxMetrics mMetrics;
    private @Nullable PropertyModel mScrimModel;
    private boolean mPopupItemSelected;
    private @Nullable @AttachmentsPopupSource Integer mPopupSource;
    private boolean mNeedUnfocusOnCancel;
    private boolean mIsPickerPending;
    private @Nullable DriveConsentDialog mDriveConsentDialog;

    private final ListObserver<Void> mListObserver =
            new ListObserver<>() {
                @Override
                public void onItemRangeInserted(ListObservable source, int index, int count) {
                    onAttachmentsChanged();
                }

                @Override
                public void onItemRangeRemoved(ListObservable source, int index, int count) {
                    onAttachmentsChanged();
                }
            };

    /* package */ FuseboxMediator(
            Context context,
            WindowAndroid windowAndroid,
            PropertyModel model,
            OmniboxResourceProvider resourceProvider,
            MonotonicObservableSupplier<TabModelSelector> tabModelSelectorSupplier,
            SettableNonNullObservableSupplier<@FuseboxState Integer> fuseboxStateSupplier,
            SettableNonNullObservableSupplier<@PopupState Integer> popupStateSupplier,
            SnackbarManager snackbarManager,
            ScrimManager scrimManager,
            Supplier<@Nullable View> scrimAnchorViewSupplier,
            BackPressManager backPressManager,
            Callback<Boolean> onInteractionCompletedCallback,
            SettableNonNullObservableSupplier<Boolean> hasAttachmentsSupplier,
            NonNullObservableSupplier<Boolean> urlTextWrappingSupplier,
            BooleanSupplier isFuseboxGuidedTourModeActiveSupplier) {
        mContext = context;
        mWindowAndroid = windowAndroid;
        mPermissionDelegate = windowAndroid;
        mModel = model;
        mResourceProvider = resourceProvider;
        mTabModelSelectorSupplier = tabModelSelectorSupplier;
        mFuseboxStateSupplier = fuseboxStateSupplier;
        mPopupStateSupplier = popupStateSupplier;
        mSnackbarManager = snackbarManager;
        mScrimManager = scrimManager;
        mScrimAnchorViewSupplier = scrimAnchorViewSupplier;
        mBackPressManager = backPressManager;
        mOnInteractionCompletedCallback = onInteractionCompletedCallback;
        mIsDesktopPlatform = OmniboxCapabilities.isDesktopPlatform();
        mHasAttachmentsSupplier = hasAttachmentsSupplier;
        mUrlTextWrappingSupplier = urlTextWrappingSupplier;
        mUrlTextWrappingSupplier.addSyncObserver(mOnTextWrappingChanged);
        mIsFuseboxGuidedTourModeActiveSupplier = isFuseboxGuidedTourModeActiveSupplier;

        mAttachmentLimitSnackbar =
                Snackbar.make(
                        context.getText(R.string.fusebox_max_attachments),
                        /* controller= */ null,
                        Snackbar.TYPE_NOTIFICATION,
                        Snackbar.UMA_FUSEBOX_MAX_ATTACHMENTS);

        mAttachmentUploadFailedSnackbar =
                Snackbar.make(
                        context.getText(R.string.fusebox_upload_failed),
                        /* controller= */ null,
                        Snackbar.TYPE_NOTIFICATION,
                        Snackbar.UMA_FUSEBOX_UPLOAD_FAILED);

        mModel.set(
                FuseboxProperties.NAVIGATE_BUTTON_CONTENT_DESCRIPTION,
                context.getString(R.string.acc_send_button_search_or_navigate));
        mModel.set(FuseboxProperties.PLUS_BUTTON_CLICKED, this::onPlusButtonClicked);
        mModel.set(FuseboxProperties.REQUEST_TYPE_BUTTON_CLICKED, this::onRequestTypeButtonClicked);

        mModel.set(FuseboxProperties.POPUP_ATTACH_TAB_PICKER_CLICKED, this::onTabPickerClicked);
        mModel.set(FuseboxProperties.POPUP_ATTACH_CAMERA_CLICKED, this::onCameraClicked);
        mModel.set(FuseboxProperties.POPUP_ATTACH_GALLERY_CLICKED, this::onImagePickerClicked);
        mModel.set(FuseboxProperties.POPUP_ATTACH_FILE_CLICKED, this::onFilePickerClicked);
        mModel.set(FuseboxProperties.POPUP_ATTACH_DRIVE_CLICKED, this::onDrivePickerClicked);
        mModel.set(FuseboxProperties.POPUP_MORE_OPTIONS_CLICKED, this::onMoreOptionsClicked);
        mModel.set(FuseboxProperties.POPUP_MORE_OPTIONS_VISIBLE, OmniboxFeatures.hasAccordion());
        mModel.set(FuseboxProperties.POPUP_ACCORDION_EXPANDED, !OmniboxFeatures.hasAccordion());
        mModel.set(FuseboxProperties.POPUP_TOOL_BUTTON_DATA_LIST, List.of());
        mModel.set(FuseboxProperties.POPUP_MODEL_BUTTON_DATA_LIST, List.of());
        mModel.set(FuseboxProperties.POPUP_RECENT_TABS_BUTTON_DATA_LIST, List.of());
        mModel.set(FuseboxProperties.POPUP_RECENT_TABS_HEADER_VISIBLE, false);
        mModel.set(FuseboxProperties.POPUP_RECENT_TABS_DIVIDER_VISIBLE, false);
        mModel.set(FuseboxProperties.POPUP_PINNED_TOOL_BUTTON_DATA_LIST, List.of());
        mModel.set(FuseboxProperties.POPUP_PINNED_SECTION_TOP_DIVIDER_VISIBLE, false);
        mModel.set(FuseboxProperties.POPUP_PINNED_SECTION_BOTTOM_DIVIDER_VISIBLE, false);

        mModel.set(
                FuseboxProperties.POPUP_ATTACHMENTS_HEADER_VISIBLE,
                !mIsDesktopPlatform && OmniboxFeatures.hasAccordion());
        mModel.set(
                FuseboxProperties.POPUP_ATTACH_TAB_PICKER_VISIBLE,
                !mIsDesktopPlatform && mTabModelSelectorSupplier.get() != null);
        mModel.set(FuseboxProperties.POPUP_ATTACH_CAMERA_VISIBLE, !mIsDesktopPlatform);
        mModel.set(FuseboxProperties.POPUP_ATTACH_GALLERY_VISIBLE, true);
        mModel.set(FuseboxProperties.POPUP_ATTACH_FILE_VISIBLE, false);
        mModel.set(FuseboxProperties.POPUP_ATTACH_DRIVE_VISIBLE, false);
        mModel.set(FuseboxProperties.POPUP_TOOL_DIVIDER_VISIBLE, false);
        mModel.set(FuseboxProperties.POPUP_TOOL_HEADER_VISIBLE, false);

        mModel.set(FuseboxProperties.POPUP_MODEL_DIVIDER_VISIBLE, false);
        mModel.set(FuseboxProperties.POPUP_MODEL_HEADER_VISIBLE, false);
        mBackPressManager.addHandler(this, BackPressHandler.Type.FUSEBOX_POPUP);
        updatePlusButtonBackgroundStyle();
        updateAnchoringMode();
    }

    /* package */ void destroy() {
        endInput();
        mBackPressManager.removeHandler(this);
        mUrlTextWrappingSupplier.removeObserver(mOnTextWrappingChanged);
    }

    public boolean wasPopupItemSelected() {
        return mPopupItemSelected;
    }

    boolean isPickerPendingForTesting() {
        return mIsPickerPending;
    }

    private void notifyInteractionCompleted(boolean actionTaken) {
        mOnInteractionCompletedCallback.onResult(actionTaken);
    }

    /**
     * Starts a picker interaction launched from the popup. Must be called before the picker is
     * launched: dismissPopup() synchronously dismisses the popup, and the pending flag keeps that
     * dismissal from completing the interaction.
     */
    @RequiresNonNull({"mMetrics", "mInput"})
    private void beginPickerInteraction(@FuseboxAttachmentButtonType int buttonType) {
        mIsPickerPending = true;
        mPopupItemSelected = true;
        dismissPopup();
        mMetrics.notifyAttachmentButtonUsed(buttonType, mInput.getRawPageClassification());
    }

    boolean handleKeyEvent(int keyCode, KeyEvent event) {
        if (mSelectionController == null) return false;
        boolean isBackwardsTab = KeyNavigationUtil.isTabBackward(event);
        boolean isForwardTab = KeyNavigationUtil.isTabForward(event);
        boolean isActivation = KeyNavigationUtil.isButtonActivate(event);

        if (isForwardTab) {
            return mSelectionController.selectNextItem();
        } else if (isBackwardsTab) {
            return mSelectionController.selectPreviousItem();
        } else if (isActivation) {
            mSelectionController.handleActivation();
            return true;
        }

        return false;
    }

    @EnsuresNonNullIf(
            value = {
                "mProfile",
                "mInput",
                "mModelList",
                "mComposeboxQueryControllerBridge",
                "mMetrics"
            })
    private boolean isInInputSession() {
        return mProfile != null
                && mInput != null
                && mModelList != null
                && mComposeboxQueryControllerBridge != null
                && mMetrics != null;
    }

    /** Returns the current display state, or {@link DisplayState#WEBSITE} if no session. */
    private @DisplayState int getDisplayState() {
        return mInput == null ? DisplayState.WEBSITE : mInput.getDisplayState();
    }

    private boolean isFulfillingInAim() {
        return mFulfillmentModeSupplier != null
                && mFulfillmentModeSupplier.get() == FulfillmentMode.AIM;
    }

    /**
     * Observes the active session's {@link FulfillmentMode} supplier for fulfillment transitions.
     *
     * @param fulfillmentModeSupplier The session supplier to observe, or {@code null} to detach.
     */
    private void setFulfillmentModeSupplier(
            @Nullable NonNullObservableSupplier<@FulfillmentMode Integer> fulfillmentModeSupplier) {
        if (mFulfillmentModeSupplier != null) {
            mFulfillmentModeSupplier.removeObserver(mOnFulfillmentModeChanged);
        }
        mFulfillmentModeSupplier = fulfillmentModeSupplier;
        if (mFulfillmentModeSupplier != null) {
            mFulfillmentModeSupplier.addSyncObserver(mOnFulfillmentModeChanged);
        }
    }

    private void onFulfillmentModeChanged() {
        updateFuseboxState();
        if (mModel.get(FuseboxProperties.POPUP_STATE) != PopupState.HIDDEN
                && mComposeboxQueryControllerBridge != null) {
            // Re-evaluate open popup checkmarks when fulfillment flips mid-session.
            updateModelForPopupInputState(
                    mComposeboxQueryControllerBridge.getInputStateSupplier().get());
        }
    }

    private void setController(@Nullable ComposeboxQueryControllerBridge controller) {
        if (mComposeboxQueryControllerBridge != null) {
            mComposeboxQueryControllerBridge
                    .getInputStateSupplier()
                    .removeObserver(mOnInputStateChanged);
            mComposeboxQueryControllerBridge
                    .getSuggestedTabsSupplier()
                    .removeObserver(mOnSuggestedTabsChanged);
        }

        mComposeboxQueryControllerBridge = controller;
        if (mComposeboxQueryControllerBridge == null) return;

        mComposeboxQueryControllerBridge
                .getInputStateSupplier()
                .addSyncObserverAndCallIfNonNull(mOnInputStateChanged);

        mComposeboxQueryControllerBridge
                .getSuggestedTabsSupplier()
                .addSyncObserver(mOnSuggestedTabsChanged);
    }

    private void setModelList(@Nullable FuseboxAttachmentModelList modelList) {
        if (mModelList == modelList) return;

        if (mModelList != null) {
            mModelList.removeObserver(mListObserver);
            mModelList.setAttachmentUploadFailedListener(null);
        }

        SimpleRecyclerViewAdapter oldAdapter = mModel.get(FuseboxProperties.ADAPTER);
        if (oldAdapter != null) {
            oldAdapter.destroy();
        }

        mModelList = modelList;

        if (mModelList != null) {
            var adapter = mModelList.createAdapter(mResourceProvider);
            mModel.set(FuseboxProperties.ADAPTER, adapter);
            mModelList.setAttachmentUploadFailedListener(this::onAttachmentUploadFailed);
            mModelList.updateVisualsForState(mBrandedColorScheme);
            mModelList.addObserver(mListObserver);
            mSelectionController = new AttachmentsSelectionController(mModelList);
            onAttachmentsChanged();
        } else {
            // Need a safe fallback.
            mModel.set(FuseboxProperties.ADAPTER, null);
            mModel.set(FuseboxProperties.ATTACHMENTS_VISIBLE, false);
            mHasAttachmentsSupplier.set(false);
            mSelectionController = null;
        }
    }

    /**
     * Called when the user begins interacting with the Omnibox.
     *
     * @param session The input state for the new session. The input may be replaced without going
     *     through the endInput() (valid -> valid). This is the case for tab switching.
     */
    /* package */ void beginInput(FuseboxSessionState session) {
        mPopupItemSelected = false;
        mIsPickerPending = false;
        mMetrics = session.getMetrics();
        mProfile = assertNonNull(session.getProfile());
        setFulfillmentModeSupplier(session.getFulfillmentModeSupplier());
        setController(session.getComposeboxQueryControllerBridge());
        setModelList(session.getFuseboxAttachmentModelList());
        setAutocompleteInput(session.getAutocompleteInput());
        onAttachmentsChanged();
        updateFuseboxState();
        updateSnackbarStyling();
    }

    /** Called when the user stops interacting with the Omnibox. */
    /* package */ void endInput() {
        dismissPopup();
        setModelList(null);
        setController(null);
        setFulfillmentModeSupplier(null);
        setAutocompleteInput(null);
        mProfile = null;
        mMetrics = null;
        mIsPickerPending = false;
        destroyDriveConsentDialog();
        updateFuseboxState();
    }

    /** Called when the current Omnibox session concludes with a user navigation. */
    void onUserNavigated() {
        if (!isInInputSession()) {
            return;
        }
        if (mInput.isFuseboxPopupUsed()
                && !mProfile.isOffTheRecord()
                && ToolModeUtils.isAimRequest(mInput.getRequestType())) {
            UserPrefs.get(mProfile).setBoolean(Pref.FUSEBOX_AIM_QUERY_SUBMITTED, true);
        }
    }

    private void setAutocompleteInput(@Nullable AutocompleteInput input) {
        if (mInput != null) {
            mInput.getRequestTypeSupplier().removeObserver(mOnAutocompleteRequestTypeChanged);
            mInput.getAutocompleteStateSupplier().removeObserver(mOnAutocompleteStateChanged);
            mInput.getDisplayStateSupplier().removeObserver(mOnDisplayStateChanged);
        }
        mInput = input;
        if (mInput == null) {
            mNeedUnfocusOnCancel = false;
            mIsPickerPending = false;
        }

        if (mInput != null) {
            // Non-null when the popup should auto-open; null means do not show.
            @AttachmentsPopupSource Integer showPopupSource = null;
            boolean shouldOpenGalleryPicker = false;
            // TODO(crbug.com/481365131): there must be a better way to do that.
            if (mInput.getRequestType() == AutocompleteRequestType.AI_MODE
                    && mInput.getFocusReason() == OmniboxFocusReason.NTP_AI_MODE) {
                FuseboxMetrics.notifyAiModeActivated(AiModeActivationSource.NTP_BUTTON);
            } else if (mInput.getRequestType() == AutocompleteRequestType.IMAGE_GENERATION
                    && mInput.getFocusReason() == OmniboxFocusReason.NTP_AI_MODE) {
                FuseboxMetrics.notifyAiModeActivated(
                        AiModeActivationSource.NTP_CREATE_IMAGE_BUTTON);
            } else if (mInput.getFocusReason() == OmniboxFocusReason.FAKE_BOX_PLUS_BUTTON_TAP) {
                mNeedUnfocusOnCancel = true;
                showPopupSource = AttachmentsPopupSource.NTP_PLUS_BUTTON;
            } else if (mInput.getFocusReason() == OmniboxFocusReason.NTP_GALLERY_CHIP_CLICKED) {
                FuseboxMetrics.notifyAiModeActivated(AiModeActivationSource.NTP_GALLERY_BUTTON);
                mNeedUnfocusOnCancel = true;
                shouldOpenGalleryPicker = true;
            }

            mInput.getRequestTypeSupplier()
                    .addSyncObserverAndCallIfNonNull(mOnAutocompleteRequestTypeChanged);
            mInput.getAutocompleteStateSupplier()
                    .addSyncObserverAndCallIfNonNull(mOnAutocompleteStateChanged);
            mInput.getDisplayStateSupplier()
                    .addSyncObserverAndCallIfNonNull(mOnDisplayStateChanged);

            // Open the popup or gallery picker after observers are registered so the session state
            // is fully set up and initial callbacks run while POPUP_STATE is still HIDDEN.
            if (showPopupSource != null) {
                showPopup(showPopupSource);
            } else if (shouldOpenGalleryPicker) {
                onImagePickerClicked();
            }
        }
    }

    private void updateSnackbarStyling() {
        boolean isIncognito = mProfile != null && mProfile.isOffTheRecord();
        @ColorInt int inverseBgColor = ChromeColors.getInverseBgColor(mContext, isIncognito);
        @StyleRes
        int textAppearanceResId =
                isIncognito
                        ? R.style.TextAppearance_TextMedium_Primary_Baseline_Dark
                        : R.style.TextAppearance_TextMedium_OnInverseSurface;

        mAttachmentUploadFailedSnackbar.setBackgroundColor(inverseBgColor);
        mAttachmentUploadFailedSnackbar.setTextAppearance(textAppearanceResId);

        mAttachmentLimitSnackbar.setBackgroundColor(inverseBgColor);
        mAttachmentLimitSnackbar.setTextAppearance(textAppearanceResId);
    }

    /** Apply a variant of the branded color scheme to Fusebox UI elements. */
    /* package */ void updateVisualsForState(@BrandedColorScheme int brandedColorScheme) {
        // Collapse LIGHT/DARK_BRANDED_THEME into APP_DEFAULT. There's no difference to fusebox and
        // switching will cause UI elements to reload the same resources.
        if (brandedColorScheme != BrandedColorScheme.INCOGNITO) {
            brandedColorScheme = BrandedColorScheme.APP_DEFAULT;
        }

        mBrandedColorScheme = brandedColorScheme;
        mModel.set(FuseboxProperties.COLOR_SCHEME, brandedColorScheme);
        if (mModelList == null) return;
        mModelList.updateVisualsForState(brandedColorScheme);
    }

    private void onRequestTypeButtonClicked() {
        if (!isInInputSession()) return;

        // Assumes that clicking the request type button always removes a visible tool/mode chip.
        FuseboxMetrics.recordChipRemovedByUser(MobileFuseboxChipType.TOOL);

        // On Desktop, dedicated button shows in specialized modes only: revert to AI Mode when
        // fulfilling in AI Mode or when attachments are present (preserving SRP attachments),
        // otherwise drop the tool directly back to Search without running full AI Mode exit logic
        // in activateSearchMode() (such as resetting the active model).
        if (ToolModeUtils.isAimRequest(mInput.getRequestType())) {
            if (!mIsDesktopPlatform) {
                activateSearchMode();
            } else if (isFulfillingInAim() || !mModelList.isEmpty()) {
                activateAiMode(
                        AutocompleteRequestType.AI_MODE, AiModeActivationSource.DEDICATED_BUTTON);
            } else {
                trySetRequestType(AutocompleteRequestType.SEARCH);
            }
        } else {
            activateAiMode(
                    AutocompleteRequestType.AI_MODE, AiModeActivationSource.DEDICATED_BUTTON);
        }
    }

    /* package */ void activateSearchMode() {
        if (trySetRequestType(AutocompleteRequestType.SEARCH)) {
            assert mModelList != null;
            if (mComposeboxQueryControllerBridge != null) {
                InputState inputState =
                        mComposeboxQueryControllerBridge.getInputStateSupplier().get();
                if (inputState != null) {
                    boolean inputHasNonDefaultModel =
                            mInput != null
                                    && mInput.getModelMode() != ModelMode.MODEL_MODE_UNSPECIFIED
                                    && mInput.getModelMode() != inputState.defaultModel;
                    boolean modelNeedsReset =
                            inputState.activeModel != inputState.defaultModel
                                    || inputHasNonDefaultModel;
                    if (modelNeedsReset) {
                        FuseboxMetrics.notifySetActiveModelSource(
                                SetActiveModelSource.RESET_FROM_ACTIVATE_SEARCH);
                        mComposeboxQueryControllerBridge.setActiveModel(inputState.defaultModel);
                        if (mInput != null) {
                            mInput.setModelMode(inputState.defaultModel);
                        }
                    } else {
                        FuseboxMetrics.notifySetActiveModelSource(
                                SetActiveModelSource.SKIPPED_FROM_ACTIVATE_SEARCH);
                    }
                }
            }
        }
    }

    private void maybeActivateAiMode(@AiModeActivationSource int activationReason) {
        if (!isInInputSession()) return;

        if (!hidePopup()) return;
        if (mInput.getRequestType() != AutocompleteRequestType.SEARCH) return;

        activateAiMode(AutocompleteRequestType.AI_MODE, activationReason);
    }

    private void activateAiMode(
            @AutocompleteRequestType int requestType,
            @AiModeActivationSource int activationReason) {
        assert ToolModeUtils.isAimRequest(requestType);
        if (!isInInputSession() || !hidePopup()) return;
        if (activationReason == AiModeActivationSource.TOOL_MENU
                && requestType == AutocompleteRequestType.AI_MODE) {
            mComposeboxQueryControllerBridge.enterExplicitAimMode();
        }
        if (mInput.getRequestType() == requestType) return;
        boolean wasConventional = ToolModeUtils.isConventionalRequest(mInput.getRequestType());
        mInput.setRequestType(requestType);
        if (wasConventional) {
            FuseboxMetrics.notifyAiModeActivated(activationReason);
        }
    }

    private void updateFuseboxState() {
        @FuseboxState int targetState;
        boolean showRequestTypeButton = shouldShowRequestTypeButton();
        boolean showPlusButton = false;
        if (!isInInputSession()) {
            targetState = FuseboxState.DISABLED;
        } else if (mInput.getAutocompleteState() == AutocompleteState.STANDBY_NO_FOCUS
                || mInput.getDisplayState() == DisplayState.DRAFTING_NO_FOCUS) {
            targetState = FuseboxState.DISABLED;
        } else if (mInput.getDisplayState() == DisplayState.DRAFTING) {
            targetState = FuseboxState.COMPACT;
        } else {
            boolean isPopover =
                    mModel.get(FuseboxProperties.FUSEBOX_LAYOUT_MODE)
                            == FuseboxLayoutMode.SUGGESTIONS_POPOVER;
            boolean isTextWrapping = mUrlTextWrappingSupplier.get();
            targetState =
                    // If we're showing the request type button...
                    showRequestTypeButton
                                    // or the text is wrapping (popover doesn't care)...
                                    || (isTextWrapping && !isPopover)
                                    // or the attachments list has elements...
                                    || !mModelList.isEmpty()
                                    // or popover with any ai request type, even when the request
                                    // button isn't showing, - expand the fusebox.
                                    || (isPopover
                                            && ToolModeUtils.isAimRequest(mInput.getRequestType()))
                            ? FuseboxState.EXPANDED
                            : FuseboxState.COMPACT;
            showPlusButton =
                    targetState == FuseboxState.EXPANDED
                            // In the open popover with dynamic AI Mode fulfillment, show the +
                            // button in Search without expanding the fusebox (which would also show
                            // the send button).
                            || (isPopover
                                    && mInput.getDisplayState() == DisplayState.SUGGESTIONS
                                    && OmniboxFeatures.isDynamicAimFulfillmentEnabled());
        }
        mFuseboxStateSupplier.set(targetState);
        mModel.set(FuseboxProperties.FUSEBOX_STATE, targetState);
        mModel.set(FuseboxProperties.PLUS_BUTTON_VISIBLE, showPlusButton);
        mModel.set(FuseboxProperties.REQUEST_TYPE_BUTTON_VISIBLE, showRequestTypeButton);
        updateAttachmentsVisibility();
        updateAnchoringMode();
    }

    private void updateAnchoringMode() {
        @AnchoringMode int targetMode;
        if (mModel.get(FuseboxProperties.FUSEBOX_LAYOUT_MODE)
                == FuseboxLayoutMode.SUGGESTIONS_POPOVER) {
            targetMode = AnchoringMode.POPOVER;
        } else if (mModel.get(FuseboxProperties.FUSEBOX_STATE) == FuseboxState.EXPANDED) {
            targetMode = AnchoringMode.TOOLBAR_MULTI_LINE;
        } else {
            targetMode = AnchoringMode.TOOLBAR_SINGLE_LINE;
        }
        mModel.set(FuseboxProperties.ANCHORING_MODE, targetMode);
    }

    private void updateAttachmentsVisibility() {
        boolean hasAttachments = mHasAttachmentsSupplier.get();
        boolean isExpanded = mModel.get(FuseboxProperties.FUSEBOX_STATE) == FuseboxState.EXPANDED;
        mModel.set(FuseboxProperties.ATTACHMENTS_VISIBLE, hasAttachments && isExpanded);
    }

    private void updatePlusButtonBackgroundStyle() {
        boolean isAiMode =
                mInput != null && mInput.getRequestType() == AutocompleteRequestType.AI_MODE;
        boolean useWideStyle =
                isAiMode
                        && mModel.get(FuseboxProperties.FUSEBOX_LAYOUT_MODE)
                                == FuseboxLayoutMode.SUGGESTIONS_POPOVER;
        mModel.set(
                FuseboxProperties.PLUS_BUTTON_BACKGROUND_STYLE,
                useWideStyle
                        ? BackgroundStyle.ALWAYS_VISIBLE_WIDE
                        : BackgroundStyle.INTERACT_ONLY_SMALL);
    }

    @SuppressWarnings("checkstyle:SimplifyBooleanReturn")
    private boolean shouldShowRequestTypeButton() {
        // Conditions here, when grouped into a single return, are difficult to parse.
        // Breaking down into explicit if/elseif/else to help understand what's going on.
        if (!isInInputSession()) {
            return false;
        } else if (mInput.isStandby()) {
            return false;
        } else if (ToolModeUtils.isConventionalRequest(mInput.getRequestType())) {
            // Never show mode button if in Search mode.
            return false;
        } else if (mInput.getRequestType() == AutocompleteRequestType.AI_MODE
                && (mIsDesktopPlatform || !isFulfillingInAim())) {
            // Desktop AI Mode only changes the status icon. On mobile, hide the AI Mode chip when
            // dynamic fulfillment still routes implicit AI Mode (e.g. a single image) to SRP.
            return false;
        }

        return true;
    }

    /**
     * Toggles the visibility of the attachments popup.
     *
     * <p>Omnibox.MobileFusebox.AttachmentsPopupToggled counts deliberate user toggles only. Every
     * open is deliberate, so the {@code true} record lives in {@link #showPopup(int)} where it also
     * covers the NTP plus button. Closing is different: {@link #dismissPopup()} runs on every close
     * (item selected, picker launched, scrim tap, back press, session end), and those are
     * intentionally excluded from this histogram, so the {@code false} record stays here with the
     * explicit plus-button close.
     */
    /* package */ void onPlusButtonClicked() {
        if (!isInInputSession()) return;

        if (mModel.get(FuseboxProperties.POPUP_STATE) == PopupState.HIDDEN) {
            // TODO(crbug.com/587918152): Consider passing an AttachmentsPopupSource parameter into
            // onPlusButtonClicked to disambiguate the caller.
            showPopup(AttachmentsPopupSource.OMNIBOX_PLUS_BUTTON);
            return;
        }

        // Resolve everything the metrics call needs before hiding: for NTP plus-menu sessions,
        // hiding the popup completes the interaction and LocationBarMediator may end the input
        // session synchronously, which clears mProfile and mMetrics.
        FuseboxMetrics metrics = mMetrics;
        Tracker tracker = TrackerFactory.getTrackerForProfile(mProfile);
        dismissPopup();
        metrics.notifyAttachmentsPopupToggled(/* toShowPopup= */ false, tracker);
    }

    /**
     * Shows the attachments popup. Records the popup impression (histograms, per-session flags and
     * the feature engagement event) regardless of whether the popup was opened from the Omnibox
     * plus button or from the NTP fakebox plus button.
     *
     * @param source Which UI affordance opened the popup.
     */
    private void showPopup(@AttachmentsPopupSource int source) {
        if (!isInInputSession()) return;
        // Prevent rapid clicks from "showing" the popup more than once.
        if (mModel.get(FuseboxProperties.POPUP_STATE) != PopupState.HIDDEN) return;
        mPopupItemSelected = false;
        mPopupSource = source;
        mInput.setFuseboxPopupUsed();

        boolean shouldShowBottomSheetPopup = OmniboxFeatures.shouldShowBottomSheetPopup();
        // Auto-expand "More options" when AI Mode is hidden inside the collapsed accordion
        // (rather than pinned above it).
        if (mIsFuseboxGuidedTourModeActiveSupplier.getAsBoolean()
                && OmniboxFeatures.hasAccordion()
                && !shouldPinToolButton(ToolMode.TOOL_MODE_UNSPECIFIED)) {
            mModel.set(FuseboxProperties.POPUP_ACCORDION_EXPANDED, true);
        }
        updateModelForCurrentTab();
        updateModelForRecentTabs();
        InputState inputState = mComposeboxQueryControllerBridge.getInputStateSupplier().get();
        updateModelForPopupInputState(inputState);
        updateAttachmentConfigs(inputState);

        @PopupState
        int targetState = shouldShowBottomSheetPopup ? PopupState.BOTTOM : PopupState.FLOATING;
        mModel.set(FuseboxProperties.POPUP_STATE, targetState);
        mPopupStateSupplier.set(targetState);
        if (mScrimManager != null) {
            if (mScrimModel != null) {
                mScrimManager.hideScrim(mScrimModel, /* animate= */ false);
            }
            mScrimModel = createScrimModel(/* isBottomSheet= */ shouldShowBottomSheetPopup);
            mScrimManager.showScrim(mScrimModel);
        }
        mBackPressStateSupplier.set(true);
        mMetrics.notifyAttachmentsPopupToggled(
                /* toShowPopup= */ true, TrackerFactory.getTrackerForProfile(mProfile));
        recordPopupButtonsShown();
    }

    private void recordPopupButtonsShown() {
        if (!isInInputSession()) return;
        for (@FuseboxAttachmentButtonType int buttonType = 0;
                buttonType < FuseboxAttachmentButtonType.COUNT;
                buttonType++) {
            if (isAttachmentButtonShown(buttonType)) {
                mMetrics.notifyAttachmentButtonShown(buttonType);
            }
        }
        recordToolButtonsShown(mModel.get(FuseboxProperties.POPUP_PINNED_TOOL_BUTTON_DATA_LIST));
        recordToolButtonsShown(mModel.get(FuseboxProperties.POPUP_TOOL_BUTTON_DATA_LIST));
        List<PopupButtonData> modelButtons =
                mModel.get(FuseboxProperties.POPUP_MODEL_BUTTON_DATA_LIST);
        if (modelButtons != null) {
            for (PopupButtonData buttonData : modelButtons) {
                assert buttonData.type == PopupButtonType.MODEL;
                FuseboxMetrics.notifyModelButtonShown(buttonData.protoId);
            }
        }
    }

    /**
     * Returns whether the popup currently displays the attachment button for {@code buttonType}.
     */
    @SuppressLint("SwitchIntDef")
    private boolean isAttachmentButtonShown(@FuseboxAttachmentButtonType int buttonType) {
        return switch (buttonType) {
            case FuseboxAttachmentButtonType.CURRENT_TAB ->
                    mModel.get(FuseboxProperties.POPUP_ATTACH_CURRENT_TAB_VISIBLE);
            case FuseboxAttachmentButtonType.TAB_PICKER ->
                    mModel.get(FuseboxProperties.POPUP_ATTACH_TAB_PICKER_VISIBLE);
            case FuseboxAttachmentButtonType.CAMERA ->
                    mModel.get(FuseboxProperties.POPUP_ATTACH_CAMERA_VISIBLE);
            case FuseboxAttachmentButtonType.GALLERY ->
                    mModel.get(FuseboxProperties.POPUP_ATTACH_GALLERY_VISIBLE);
            case FuseboxAttachmentButtonType.FILES ->
                    mModel.get(FuseboxProperties.POPUP_ATTACH_FILE_VISIBLE);
            case FuseboxAttachmentButtonType.DRIVE_FILES ->
                    mModel.get(FuseboxProperties.POPUP_ATTACH_DRIVE_VISIBLE);
            case FuseboxAttachmentButtonType.RECENT_TAB ->
                    mModel.get(FuseboxProperties.POPUP_RECENT_TABS_HEADER_VISIBLE);
            default -> false;
        };
    }

    private static void recordToolButtonsShown(@Nullable List<PopupButtonData> toolButtons) {
        if (toolButtons == null) return;
        for (PopupButtonData buttonData : toolButtons) {
            assert buttonData.type == PopupButtonType.TOOL;
            FuseboxMetrics.notifyToolButtonShown(buttonData.protoId);
        }
    }

    /**
     * Creates the scrim shown behind the popup. The scrim consumes touches outside the popup so
     * they don't reach the views behind it. The floating popup uses a transparent scrim, while the
     * bottom sheet popup uses the default dimmed scrim that also tints the status bar.
     *
     * @param isBottomSheet Whether the popup is presented as a bottom sheet.
     */
    private PropertyModel createScrimModel(boolean isBottomSheet) {
        PropertyModel scrimModel =
                new PropertyModel.Builder(ScrimProperties.ALL_KEYS)
                        .with(ScrimProperties.ANCHOR_VIEW, mScrimAnchorViewSupplier.get())
                        .with(ScrimProperties.SHOW_IN_FRONT_OF_ANCHOR_VIEW, true)
                        .with(ScrimProperties.CLICK_DELEGATE, this::dismissPopup)
                        .with(ScrimProperties.AFFECTS_STATUS_BAR, isBottomSheet)
                        .build();
        if (!isBottomSheet) {
            scrimModel.set(ScrimProperties.BACKGROUND_COLOR, Color.TRANSPARENT);
        }
        return scrimModel;
    }

    /**
     * Called when the context popup window is dismissed. Completes the interaction unless a picker
     * launched from the popup is still pending.
     */
    void onPopupDismissed() {
        handleHidePopup();
        if (!mIsPickerPending) {
            notifyInteractionCompleted(mPopupItemSelected);
        }
    }

    /** Hides the popup if currently shown. */
    /* package */ boolean handleHidePopup() {
        if (mModel.get(FuseboxProperties.POPUP_STATE) == PopupState.HIDDEN) {
            return false;
        } else {
            dismissPopup();
            return true;
        }
    }

    /**
     * Hides the popup and reports whether the input session survived it.
     *
     * <p>Dismissing the popup synchronously completes the interaction. For sessions where the popup
     * does not imply Omnibox focus (NTP plus menu), LocationBarMediator may respond by ending the
     * input session, which clears mInput, mProfile, mModelList and mMetrics. Callers that keep
     * using session state afterwards must stop when this returns false.
     *
     * @return Whether the input session is still active after the popup was hidden.
     */
    @CheckResult
    @EnsuresNonNullIf(
            value = {
                "mProfile",
                "mInput",
                "mModelList",
                "mComposeboxQueryControllerBridge",
                "mMetrics"
            })
    private boolean hidePopup() {
        dismissPopup();
        return isInInputSession();
    }

    /**
     * Hides the popup without checking the session afterwards. Only for callers that do not touch
     * session state after the call (session teardown, picker launches with the pending flag set, or
     * when all needed state was captured beforehand); everyone else uses {@link #hidePopup()}.
     */
    private void dismissPopup() {
        if (mModel.get(FuseboxProperties.POPUP_STATE) != PopupState.HIDDEN) {
            FuseboxMetrics.notifyAttachmentsPopupClosed(
                    mPopupItemSelected, assertNonNull(mPopupSource));
        }
        mPopupSource = null;
        if (OmniboxFeatures.hasAccordion()) {
            mModel.set(FuseboxProperties.POPUP_ACCORDION_EXPANDED, false);
        }
        mModel.set(FuseboxProperties.POPUP_STATE, PopupState.HIDDEN);
        mPopupStateSupplier.set(PopupState.HIDDEN);
        if (mScrimModel != null) {
            mScrimManager.hideScrim(mScrimModel, /* animate= */ true);
            mScrimModel = null;
        }
        mBackPressStateSupplier.set(false);
    }

    // BackpressHandler implementation.

    @Override
    public @BackPressResult int handleBackPress() {
        if (handleHidePopup()) {
            return BackPressResult.SUCCESS;
        }
        return BackPressResult.FAILURE;
    }

    @Override
    public NonNullObservableSupplier<Boolean> getHandleBackPressChangedSupplier() {
        return mBackPressStateSupplier;
    }

    // end BackpressHandler implementation.

    private void updateModelForCurrentTab() {
        if (!isInInputSession()) return;
        var tabSelector = mTabModelSelectorSupplier.get();
        var shouldShowCurrentTab =
                tabSelector != null
                        && tabSelector.getCurrentTab() != null
                        && !mModelList
                                .getAttachedTabIds()
                                .contains(tabSelector.getCurrentTab().getId())
                        && !mIsDesktopPlatform
                        && OmniboxFeatures.sAllowCurrentTab.getValue();

        mModel.set(FuseboxProperties.POPUP_ATTACH_CURRENT_TAB_VISIBLE, shouldShowCurrentTab);
        if (!shouldShowCurrentTab) return;

        TabModelSelector tabModelSelector = mTabModelSelectorSupplier.get();
        assumeNonNull(tabModelSelector);
        Tab currentTab = assumeNonNull(tabModelSelector.getCurrentTab());
        boolean tabIsEligible =
                FuseboxTabUtils.isTabEligibleForAttachment(currentTab)
                        && FuseboxTabUtils.isTabActive(currentTab);

        if (tabIsEligible) {
            mModel.set(FuseboxProperties.POPUP_ATTACH_CURRENT_TAB_VISIBLE, true);
            mModel.set(
                    FuseboxProperties.POPUP_ATTACH_CURRENT_TAB_CLICKED,
                    () -> onAddCurrentTab(currentTab));
            mModel.set(
                    FuseboxProperties.POPUP_ATTACH_CURRENT_TAB_FAVICON,
                    mResourceProvider.getTabFavicon(currentTab));
        } else {
            mModel.set(FuseboxProperties.POPUP_ATTACH_CURRENT_TAB_VISIBLE, false);
        }
    }

    private void onAddCurrentTab(Tab tab) {
        addTabAttachment(tab, FuseboxAttachmentButtonType.CURRENT_TAB);
    }

    private void updateModelForRecentTabs() {
        if (!isInInputSession() || !mIsDesktopPlatform) return;
        var selector = mTabModelSelectorSupplier.get();
        if (selector == null) {
            mModel.set(FuseboxProperties.POPUP_RECENT_TABS_BUTTON_DATA_LIST, List.of());
            mModel.set(FuseboxProperties.POPUP_RECENT_TABS_HEADER_VISIBLE, false);
            mModel.set(FuseboxProperties.POPUP_RECENT_TABS_DIVIDER_VISIBLE, false);
            return;
        }

        Set<Integer> attachedIds = mModelList.getAttachedTabIds();
        List<Tab> eligibleTabs = FuseboxTabUtils.getEligibleRecentTabs(selector, attachedIds);

        List<PopupButtonData> recentTabButtons = buildRecentTabButtons(eligibleTabs);

        boolean hasRecentTabs = !recentTabButtons.isEmpty();
        mModel.set(FuseboxProperties.POPUP_RECENT_TABS_BUTTON_DATA_LIST, recentTabButtons);
        mModel.set(FuseboxProperties.POPUP_RECENT_TABS_HEADER_VISIBLE, hasRecentTabs);
        mModel.set(FuseboxProperties.POPUP_RECENT_TABS_DIVIDER_VISIBLE, hasRecentTabs);
    }

    private List<PopupButtonData> buildRecentTabButtons(List<Tab> eligibleTabs) {
        List<PopupButtonData> buttons = new ArrayList<>();
        for (int i = 0; i < eligibleTabs.size(); i++) {
            Tab tab = eligibleTabs.get(i);
            Bitmap favicon = mResourceProvider.getTabFavicon(tab);

            buttons.add(
                    new PopupButtonData.Builder()
                            .setType(PopupButtonType.RECENT_TAB)
                            .setOnClicked((data) -> onAddRecentTab(tab))
                            .setText(tab.getTitle())
                            .setFavicon(favicon)
                            .setEnabled(true)
                            .build());
        }
        return buttons;
    }

    private void onAddRecentTab(Tab tab) {
        addTabAttachment(tab, FuseboxAttachmentButtonType.RECENT_TAB);
    }

    private void addTabAttachment(Tab tab, @FuseboxAttachmentButtonType int source) {
        if (!isInInputSession()) return;
        mMetrics.notifyAttachmentButtonUsed(source, mInput.getRawPageClassification());
        mPopupItemSelected = true;
        maybeActivateAiMode(AiModeActivationSource.IMPLICIT);
        // Handle sessions where the popup does not imply Omnibox focus (NTP plus menu): hiding
        // the popup completes the interaction, and LocationBarMediator may end the input session
        // synchronously in response.
        if (!isInInputSession()) return;

        if (!FuseboxTabUtils.hasLoadedContent(tab)) {
            TabLoadingService.getInstance().queueLoadIfNeeded(tab);
        }

        Set<Integer> currentAttachedIds = mModelList.getAttachedTabIds();
        if (currentAttachedIds.contains(tab.getId())) return;
        var attachment =
                FuseboxAttachment.forTab(
                        tab, isCurrentTab(tab), source, /* isSuggestedTab= */ false);

        mModelList.add(attachment);
    }

    private boolean hasUserAddedAttachments() {
        if (mModelList == null) return false;
        for (int i = 0; i < mModelList.size(); i++) {
            if (!mModelList.get(i).isSuggestedTab) {
                return true;
            }
        }
        return false;
    }

    private void onAttachmentsChanged() {
        if (!isInInputSession()) return;
        updateFuseboxState();
        mHasAttachmentsSupplier.set(!mModelList.isEmpty());
        updateAttachmentsVisibility();
        if (!mIsPickerPending && mNeedUnfocusOnCancel && hasUserAddedAttachments()) {
            mNeedUnfocusOnCancel = false;
        }
    }

    private void onTabPickerClicked() {
        if (!isInInputSession()) return;

        Intent intent = ChromeItemPickerUtils.createChromeItemPickerIntent(mContext);
        if (intent == null) {
            FuseboxMetrics.recordTabPickerOutcome(MobileFuseboxPickerOutcome.LOCAL_ERROR);
            return;
        }
        ProfileTokenUtils.addProfileToIntent(mProfile, intent);

        beginPickerInteraction(FuseboxAttachmentButtonType.TAB_PICKER);
        TabLoadingService.getInstance().checkpointLoadDurations(mModelList.getAttachedTabIds());

        ArrayList<Integer> tabIds = new ArrayList<>(mModelList.getAttachedTabIds());
        intent.putIntegerArrayListExtra(ChromeItemPickerExtras.EXTRA_PRESELECTED_TAB_IDS, tabIds);

        TabModelSelector selector = mTabModelSelectorSupplier.get();
        boolean isIncognito = selector != null && selector.isIncognitoBrandedModelSelected();
        intent.putExtra(ChromeItemPickerExtras.EXTRA_IS_INCOGNITO_BRANDED, isIncognito);

        int maxAllowedTabs = tabIds.size() + mModelList.getRemainingAttachments();
        intent.putExtra(ChromeItemPickerExtras.EXTRA_ALLOWED_SELECTION_COUNT, maxAllowedTabs);

        intent.putExtra(ChromeItemPickerExtras.EXTRA_SHOULD_SHOW_SELECT_TABS_IPH, true);
        mWindowAndroid.showCancelableIntent(
                intent, this::onTabPickerResult, R.string.low_memory_error);
    }

    private void abortTabPicker() {
        if (mModelList != null) {
            TabLoadingService.getInstance().checkpointLoadDurations(mModelList.getAttachedTabIds());
        }
        handlePickerCanceled();
    }

    private void handlePickerCanceled() {
        mIsPickerPending = false;
        if (!isInInputSession()) return;
        if (mNeedUnfocusOnCancel) {
            mNeedUnfocusOnCancel = false;
            notifyInteractionCompleted(/* actionTaken= */ false);
        }
    }

    private void handlePickerSucceeded() {
        mIsPickerPending = false;
        if (!isInInputSession()) return;
        if (mNeedUnfocusOnCancel) {
            mNeedUnfocusOnCancel = false;
            notifyInteractionCompleted(/* actionTaken= */ true);
        }
    }

    @VisibleForTesting
    /* package */ void onTabPickerResult(int resultCode, @Nullable Intent data) {
        if (!isInInputSession()) return;

        // Explicit error returned by the picker activity.
        if (data != null && data.hasExtra(ChromeItemPickerExtras.EXTRA_ITEM_PICKER_ERROR)) {
            onAttachmentUploadFailed();
            FuseboxMetrics.recordTabPickerOutcome(MobileFuseboxPickerOutcome.LOCAL_ERROR);
            abortTabPicker();
            return;
        }

        // Manual user exit (canceled, dismissed, or back-pressed).
        if (resultCode != Activity.RESULT_OK) {
            FuseboxMetrics.recordTabPickerOutcome(MobileFuseboxPickerOutcome.MANUAL_USER_EXIT);
            abortTabPicker();
            return;
        }

        // Malformed success: RESULT_OK claimed, but tab IDs payload is missing.
        List<Integer> tabIds = ChromeItemPickerUtils.getSelectedTabIdsFromIntent(data);
        if (tabIds == null) {
            FuseboxMetrics.recordTabPickerOutcome(MobileFuseboxPickerOutcome.LOCAL_ERROR);
            abortTabPicker();
            return;
        }

        Set<Integer> selectedTabIds = new HashSet<>(tabIds);
        if (!mModelList.getAttachedTabIds().containsAll(selectedTabIds)) {
            FuseboxMetrics.recordTabPickerOutcome(MobileFuseboxPickerOutcome.ATTACHMENT_ADDED);
        }
        TrackerFactory.getTrackerForProfile(mProfile)
                .notifyEvent(EventConstants.FUSEBOX_TAB_PICKER_TAB_ATTACHED);
        TabLoadingService.getInstance().checkpointLoadDurations(selectedTabIds);
        updateCurrentlyAttachedTabs(selectedTabIds);
        mPopupItemSelected = true;
        if (!mModelList.isEmpty()) {
            maybeActivateAiMode(AiModeActivationSource.IMPLICIT);
        }
        handlePickerSucceeded();
    }

    @VisibleForTesting
    void onAttachmentUploadFailed() {
        mSnackbarManager.showSnackbar(mAttachmentUploadFailedSnackbar);
    }

    @VisibleForTesting
    void onAttachmentLimitReached() {
        mSnackbarManager.showSnackbar(mAttachmentLimitSnackbar);
    }

    /**
     * Reconciles the model list attachments with a new set of selected tab IDs by removing
     * deselected tabs and adding newly selected tabs in one pass.
     *
     * @param selectedTabIds The set of Tab IDs (as Integer) that are now selected by the user.
     */
    @VisibleForTesting
    /* package */ void updateCurrentlyAttachedTabs(Set<Integer> selectedTabIds) {
        if (!isInInputSession()) return;
        TabModelSelector tabModelSelector = mTabModelSelectorSupplier.get();
        if (tabModelSelector == null) return;

        Set<Integer> currentAttachedIds = mModelList.getAttachedTabIds();
        Set<Integer> newlyAddedTabIds = new HashSet<>(selectedTabIds);
        newlyAddedTabIds.removeAll(currentAttachedIds);
        if (!newlyAddedTabIds.isEmpty()) {
            FuseboxMetrics.recordTabPickerTabsAttached(newlyAddedTabIds.size());
        }
        boolean isPartOfMultiTabSelection = newlyAddedTabIds.size() > 1;

        try (var ignored = mModelList.beginBatchEdit()) {
            mModelList.removeTabsNotInSet(selectedTabIds);

            for (int id : newlyAddedTabIds) {
                Tab tab = tabModelSelector.getTabById(id);
                if (tab == null) continue;
                FuseboxAttachment attachment =
                        FuseboxAttachment.forTab(
                                tab,
                                isCurrentTab(tab),
                                FuseboxAttachmentButtonType.TAB_PICKER,
                                /* isSuggestedTab= */ false);
                attachment.setIsPartOfMultiTabSelection(isPartOfMultiTabSelection);
                mModelList.add(attachment);
            }
        }
    }

    private void reconcileSuggestedTabs(List<SuggestedTabInfo> suggestedTabs) {
        if (!isInInputSession()) return;
        if (mModelList == null) return;

        // First, clear any existing suggested chips.
        mModelList.removeSuggestedTabs();

        if (suggestedTabs.isEmpty()) return;

        TabModelSelector selector = mTabModelSelectorSupplier.get();
        if (selector == null) return;

        Set<Integer> attachedTabIds = mModelList.getAttachedTabIds();
        for (SuggestedTabInfo info : suggestedTabs) {
            if (!attachedTabIds.contains(info.tabId)) {
                Tab tab = selector.getTabById(info.tabId);
                if (tab == null) continue;

                if (mModelList.getRemainingAttachments() == 0) break;

                var attachment =
                        FuseboxAttachment.forTab(
                                tab,
                                /* bypassTabCache= */ false,
                                FuseboxAttachmentButtonType.SUGGESTED_TAB,
                                /* isSuggestedTab= */ true);
                if (mModelList.add(attachment)) {
                    mMetrics.notifyAttachmentButtonShown(FuseboxAttachmentButtonType.SUGGESTED_TAB);
                }
            }
        }
    }

    private void onCameraClicked() {
        if (!isInInputSession()) return;

        beginPickerInteraction(FuseboxAttachmentButtonType.CAMERA);

        if (mPermissionDelegate.hasPermission(Manifest.permission.CAMERA)) {
            launchCamera();
        } else {
            mPermissionDelegate.requestPermissions(
                    new String[] {Manifest.permission.CAMERA},
                    (permissions, grantResults) -> {
                        if (grantResults.length > 0
                                && grantResults[0] == PackageManager.PERMISSION_GRANTED) {
                            launchCamera();
                        } else {
                            handlePickerCanceled();
                        }
                    });
        }
    }

    private void onAutocompleteRequestTypeChanged(@AutocompleteRequestType Integer type) {
        updateFuseboxState();
        mModel.set(FuseboxProperties.REQUEST_TYPE, type);

        if (isInInputSession()) {
            if (!ToolModeUtils.isAimRequest(type)) {
                mModelList.clear();
            } else if (type != AutocompleteRequestType.AI_MODE) {
                mModelList.removeSuggestedTabs();
            }
        }

        if (!isInInputSession()) return;
        InputState inputState =
                mComposeboxQueryControllerBridge != null
                        ? mComposeboxQueryControllerBridge.getInputStateSupplier().get()
                        : null;
        if (inputState != null) {
            applyInputState(inputState);
        } else {
            // Client controlled mode, or an input state that never arrived. Derive the tool from
            // the request type so the chip and send button are still described correctly.
            updateRequestTypeButtonProperties(
                    ToolModeUtils.getToolModeForRequestType(type, mHasAttachmentsSupplier.get()),
                    /* toolConfig= */ null);
        }

        updatePlusButtonBackgroundStyle();
    }

    private PopupButtonData createAiModeToolButtonData() {
        boolean selected =
                mInput != null
                        && mInput.getRequestType() == AutocompleteRequestType.AI_MODE
                        && isFulfillingInAim();
        return new PopupButtonData.Builder()
                .setType(PopupButtonType.TOOL)
                .setOnClicked(this::onDynamicButtonClicked)
                .setText(mContext.getString(R.string.ai_mode_entrypoint_label))
                .setSubtext(getToolSubtext(ToolMode.TOOL_MODE_UNSPECIFIED, /* menuTooltip= */ null))
                .setIconId(IconResourceIds.SEARCH_LOUPE_WITH_SPARKLE)
                .setEnabled(true)
                .setSelected(selected)
                .setHighlighted(mIsFuseboxGuidedTourModeActiveSupplier.getAsBoolean())
                .setProtoId(ToolMode.TOOL_MODE_UNSPECIFIED)
                .build();
    }

    /**
     * Returns the subtext to display for {@code toolMode}, preferring {@code menuTooltip} for
     * eligible tools and falling back to client-defined strings.
     */
    @VisibleForTesting
    String getToolSubtext(@ToolMode int toolMode, @Nullable String menuTooltip) {
        if (!OmniboxFeatures.hasAccordion()) {
            return "";
        }

        if (canUseMenuTooltipAsSubtext(toolMode) && !TextUtils.isEmpty(menuTooltip)) {
            return menuTooltip;
        }

        @StringRes
        int resId =
                switch (toolMode) {
                    case ToolMode.TOOL_MODE_UNSPECIFIED -> R.string.fusebox_ai_mode_subtext;
                    case ToolMode.TOOL_MODE_IMAGE_GEN -> R.string.fusebox_create_image_subtext;
                    case ToolMode.TOOL_MODE_CANVAS -> R.string.fusebox_canvas_subtext;
                    case ToolMode.TOOL_MODE_GEMINI_PRO -> R.string.fusebox_ptm_tool_subtext;
                    default -> Resources.ID_NULL;
                };
        return resId != Resources.ID_NULL ? mResourceProvider.getString(resId) : "";
    }

    /** Returns whether the server menu tooltip of {@code toolMode} can be shown as its subtext. */
    private static boolean canUseMenuTooltipAsSubtext(@ToolMode int toolMode) {
        return switch (toolMode) {
            // The menu tooltips of these tools hold longer desktop hover descriptions rather than
            // short mobile subtexts. Keep their client strings until ToolConfig adds a dedicated
            // subtext field.
            case ToolMode.TOOL_MODE_UNSPECIFIED,
                    ToolMode.TOOL_MODE_DEEP_SEARCH,
                    ToolMode.TOOL_MODE_CANVAS,
                    ToolMode.TOOL_MODE_IMAGE_GEN,
                    ToolMode.TOOL_MODE_IMAGE_GEN_UPLOAD ->
                    false;
            // Other tools, including future launches, use the server menu tooltip by default so
            // their subtexts can be configured without client changes.
            default -> true;
        };
    }

    private void launchCamera() {
        // Ask for a small-sized bitmap as a direct reply (passing no `EXTRA_OUTPUT` uri).
        // This should be sufficiently good, offering image of around 200-300px on the long edge.
        var i = new Intent(MediaStore.ACTION_IMAGE_CAPTURE);

        mWindowAndroid.showCancelableIntent(
                i,
                (resultCode, data) -> {
                    if (resultCode != Activity.RESULT_OK
                            || data == null
                            || data.getExtras() == null) {
                        handlePickerCanceled();
                        return;
                    }

                    var bitmap = (Bitmap) data.getExtras().get("data");
                    if (bitmap == null) {
                        handlePickerCanceled();
                        return;
                    }

                    long startTime = SystemClock.elapsedRealtime();
                    ByteArrayOutputStream byteArrayOutputStream = new ByteArrayOutputStream();
                    bitmap.compress(CompressFormat.PNG, 100, byteArrayOutputStream);
                    byte[] dataBytes = byteArrayOutputStream.toByteArray();
                    var attachment =
                            FuseboxAttachment.forImage(
                                    new BitmapDrawable(mContext.getResources(), bitmap),
                                    /* title= */ "",
                                    "image/png",
                                    startTime,
                                    FuseboxAttachmentButtonType.CAMERA);
                    uploadAndAddFile(attachment, dataBytes);
                    handlePickerSucceeded();
                },
                R.string.low_memory_error);
    }

    private void onImagePickerClicked() {
        if (!isInInputSession()) return;

        beginPickerInteraction(FuseboxAttachmentButtonType.GALLERY);

        Intent intent;
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU) {
            intent =
                    new Intent(MediaStore.ACTION_PICK_IMAGES)
                            .setType(MimeTypeUtils.IMAGE_ANY_MIME_TYPE)
                            .putExtra(
                                    MediaStore.EXTRA_PICK_IMAGES_MAX,
                                    mModelList.getRemainingAttachments());
        } else {
            intent =
                    new Intent(Intent.ACTION_PICK)
                            .setDataAndType(
                                    MediaStore.Images.Media.INTERNAL_CONTENT_URI,
                                    MimeTypeUtils.IMAGE_ANY_MIME_TYPE)
                            .putExtra(Intent.EXTRA_ALLOW_MULTIPLE, /* value= */ true);
        }
        intent.addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION);

        mWindowAndroid.showCancelableIntent(
                intent,
                (resultCode, data) -> {
                    if (resultCode != Activity.RESULT_OK || data == null) {
                        handlePickerCanceled();
                        return;
                    }
                    if (!isInInputSession()) return;

                    try (var batchToken = mModelList.beginBatchEdit()) {
                        var uris = extractUrisFromResult(data);
                        if (uris.isEmpty()) {
                            handlePickerCanceled();
                            return;
                        }
                        for (var uri : uris) {
                            fetchAttachmentDetails(
                                    uri,
                                    this::onFileAttachmentFetched,
                                    FuseboxAttachmentButtonType.GALLERY);
                        }
                    }
                    handlePickerSucceeded();
                },
                R.string.low_memory_error);
    }

    private void onDrivePickerClicked() {
        if (!isInInputSession()) return;

        beginPickerInteraction(FuseboxAttachmentButtonType.DRIVE_FILES);

        Profile requestProfile = mProfile;
        boolean wasUnfocusedWhenDriveTapped =
                mInput.getDisplayState() == DisplayState.DRAFTING_NO_FOCUS;
        DriveDisclaimerBridge.checkConsentStatus(
                requestProfile,
                status -> {
                    // The session that requested the check ended or was replaced, which clears
                    // the pending picker. Leave the current session untouched.
                    if (!mIsPickerPending) return;

                    // The user unfocused the URL bar (e.g. pressed ESC) during the check.
                    boolean lostFocusDuringConsentCheck =
                            !wasUnfocusedWhenDriveTapped
                                    && getDisplayState() == DisplayState.DRAFTING_NO_FOCUS;
                    onDriveConsentStatus(requestProfile, lostFocusDuringConsentCheck, status);
                });
    }

    private void onDriveConsentStatus(
            Profile requestProfile,
            boolean lostFocusDuringConsentCheck,
            @DisclaimerStatus int status) {
        if (!isInInputSession() || mProfile != requestProfile || lostFocusDuringConsentCheck) {
            handlePickerCanceled();
            return;
        }

        switch (status) {
            case DisclaimerStatus.ACCEPTED -> launchDrivePicker(mProfile);
            case DisclaimerStatus.NOT_ACCEPTED -> showDriveConsentDialog(mProfile);
            case DisclaimerStatus.RESTRICTED -> {
                FuseboxMetrics.recordDrivePermissionDeniedReason(
                        DrivePermissionDeniedReason.ACCOUNT_RESTRICTED);
                onDrivePermissionDenied();
            }
        }
    }

    private void showDriveConsentDialog(Profile requestProfile) {
        destroyDriveConsentDialog();
        mDriveConsentDialog =
                DriveConsentDialog.show(
                        mWindowAndroid,
                        requestProfile,
                        granted -> onDriveConsentResult(requestProfile, granted));
    }

    private void onDriveConsentResult(Profile requestProfile, boolean granted) {
        mDriveConsentDialog = null;
        if (!isInInputSession() || mProfile != requestProfile) return;

        if (granted) {
            launchDrivePicker(requestProfile);
        } else {
            onDrivePermissionDenied();
        }
    }

    private void onDrivePermissionDenied() {
        FuseboxMetrics.recordDrivePickerOutcome(MobileFuseboxPickerOutcome.PERMISSION_DENIED);
        handlePickerCanceled();
    }

    /**
     * Dismisses and destroys any active Drive consent dialog.
     *
     * <p>This is invoked during {@link #endInput()} (and defensively before showing a new dialog in
     * {@link #showDriveConsentDialog(Profile)}). It is only destroyed when the Omnibox session
     * fully terminates because the dialog is an app-level modal overlaying the window; transient
     * focus or display state changes (such as defocusing the URL bar) must not interrupt the user's
     * in-progress consent flow. Destroying it on session end ensures the dialog cannot linger on
     * screen over a concluded session.
     */
    private void destroyDriveConsentDialog() {
        if (mDriveConsentDialog == null) return;
        mDriveConsentDialog.destroy();
        mDriveConsentDialog = null;
    }

    private void launchDrivePicker(Profile profile) {
        long startTime = TimeUtils.elapsedRealtimeMillis();
        DriveFilePickerClient.getInstance()
                .launchPicker(
                        mWindowAndroid,
                        profile,
                        /* mimeTypes= */ null,
                        /* allowMultiSelect= */ true)
                .then(
                        files -> {
                            if (files.isEmpty()) {
                                FuseboxMetrics.recordDrivePickerOutcome(
                                        MobileFuseboxPickerOutcome.MANUAL_USER_EXIT);
                                handlePickerCanceled();
                                return;
                            }
                            if (!isInInputSession()) return;

                            FuseboxMetrics.recordDrivePickerOutcome(
                                    MobileFuseboxPickerOutcome.ATTACHMENT_ADDED);
                            try (var batchToken = mModelList.beginBatchEdit()) {
                                for (var metadata : files) {
                                    if (mModelList.getRemainingAttachments() == 0) {
                                        onAttachmentLimitReached();
                                        break;
                                    }
                                    FuseboxMetrics.recordDriveDocumentType(
                                            metadata.mimeType, metadata.title);
                                    uploadAndAddAttachment(
                                            FuseboxAttachment.forDrive(
                                                    mContext,
                                                    metadata,
                                                    startTime,
                                                    FuseboxAttachmentButtonType.DRIVE_FILES));
                                }
                            }
                            handlePickerSucceeded();
                        },
                        exception -> {
                            FuseboxMetrics.recordDrivePickerOutcome(
                                    MobileFuseboxPickerOutcome.LOCAL_ERROR);
                            handlePickerCanceled();
                        });
    }

    private void onFilePickerClicked() {
        if (!isInInputSession()) return;

        beginPickerInteraction(FuseboxAttachmentButtonType.FILES);

        String mimeType =
                ChromeFeatureList.sLensSendRawFileMediaTypes.isEnabled()
                        ? MimeTypeUtils.ALL_FILE_TYPES_MIME_TYPE
                        : MimeTypeUtils.PDF_MIME_TYPE;
        var i =
                new Intent(Intent.ACTION_OPEN_DOCUMENT)
                        .addCategory(Intent.CATEGORY_OPENABLE)
                        .setType(mimeType)
                        .putExtra(Intent.EXTRA_ALLOW_MULTIPLE, /* value= */ true)
                        .addFlags(
                                Intent.FLAG_GRANT_READ_URI_PERMISSION
                                        | Intent.FLAG_GRANT_PERSISTABLE_URI_PERMISSION);

        mWindowAndroid.showCancelableIntent(
                i,
                (resultCode, data) -> {
                    if (resultCode != Activity.RESULT_OK || data == null) {
                        handlePickerCanceled();
                        return;
                    }
                    if (!isInInputSession()) return;

                    try (var batchToken = mModelList.beginBatchEdit()) {
                        var uris = extractUrisFromResult(data);
                        if (uris.isEmpty()) {
                            handlePickerCanceled();
                            return;
                        }
                        for (var uri : uris) {
                            fetchAttachmentDetails(
                                    uri,
                                    this::onFileAttachmentFetched,
                                    FuseboxAttachmentButtonType.FILES);
                        }
                    }
                    handlePickerSucceeded();
                },
                /* errorId= */ android.R.string.cancel);
    }

    @VisibleForTesting
    /* package */ void fetchAttachmentDetails(
            Uri uri,
            Callback<@Nullable PendingFileAttachment> callback,
            @FuseboxAttachmentButtonType int buttonType) {
        new FuseboxAttachmentDetailsFetcher(
                        mContext, mContext.getContentResolver(), uri, callback, buttonType)
                .executeOnExecutor(AsyncTask.THREAD_POOL_EXECUTOR);
    }

    private void onFileAttachmentFetched(@Nullable PendingFileAttachment pendingFile) {
        if (pendingFile == null) {
            onAttachmentUploadFailed();
            return;
        }
        uploadAndAddFile(pendingFile.attachment, pendingFile.data);
    }

    /** Uploads a local file attachment with its transient bytes and adds it to the toolbar. */
    @VisibleForTesting
    void uploadAndAddFile(FuseboxAttachment attachment, byte[] data) {
        if (!isInInputSession()) {
            return;
        }
        mModelList.addFile(attachment, data);
        maybeActivateAiMode(AiModeActivationSource.IMPLICIT);
    }

    /**
     * Add an attachment to the Fusebox toolbar.
     *
     * @param attachment Contains information about the input that will be added as context.
     */
    /* package */ void uploadAndAddAttachment(@Nullable FuseboxAttachment attachment) {
        if (attachment == null) {
            onAttachmentUploadFailed();
            return;
        }
        if (!isInInputSession()) return;

        // Use FuseboxModelList's unified add method.
        mModelList.add(attachment);
        maybeActivateAiMode(AiModeActivationSource.IMPLICIT);
    }

    // Parse GET_CONTENT response, extracting single- or multiple image selections.
    private static List<Uri> extractUrisFromResult(Intent data) {
        List<Uri> out = new ArrayList<>();
        ClipData clip = data.getClipData();
        if (clip != null) {
            for (int i = 0; i < clip.getItemCount(); i++) {
                Uri u = clip.getItemAt(i).getUri();
                if (u != null) out.add(u);
            }
        } else {
            Uri single = data.getData();
            if (single != null) out.add(single);
        }
        return out;
    }

    private boolean isCurrentTab(Tab tab) {
        if (mTabModelSelectorSupplier == null || mTabModelSelectorSupplier.get() == null) {
            return false;
        }
        return mTabModelSelectorSupplier.get().getCurrentTab() == tab;
    }

    private void onInputStateChange(InputState inputState) {
        applyInputState(inputState);

        if (mModel.get(FuseboxProperties.POPUP_STATE) != PopupState.HIDDEN) {
            updateAttachmentConfigs(inputState);
        }
    }

    private void applyInputState(InputState inputState) {
        // Note that some of the time that this method is called in the middle of beginInput(), so
        // checking avoid checking isInInputSession() or using mModelList.

        updateRequestTypeButtonProperties(inputState.activeTool, getActiveToolConfig(inputState));

        if (mModel.get(FuseboxProperties.POPUP_STATE) != PopupState.HIDDEN) {
            updateModelForPopupInputState(inputState);
        }
    }

    /**
     * Populates the request type button and send button properties. {@code toolConfig} is the
     * server description of {@code activeTool}, and is null in client controlled mode or whenever
     * the server shipped no config for the tool.
     */
    private void updateRequestTypeButtonProperties(
            @ToolMode int activeTool, @Nullable ToolConfig toolConfig) {
        @IconResourceIds int iconId = getRequestTypeButtonIconId(toolConfig);
        mModel.set(
                FuseboxProperties.NAVIGATE_BUTTON_CONTENT_DESCRIPTION,
                getNavigateButtonContentDescription(toolConfig));
        mModel.set(FuseboxProperties.REQUEST_TYPE_BUTTON_ICON_ID, iconId);
        mModel.set(
                FuseboxProperties.REQUEST_TYPE_BUTTON_TEXT,
                getRequestTypeButtonText(activeTool, toolConfig));
    }

    private void updateModelForPopupInputState(@Nullable InputState inputState) {
        boolean disableTabsForCanvas = OmniboxFeatures.sOmniboxDisableTabsForCanvas.isEnabled();
        boolean isCanvasActive =
                mInput != null && mInput.getRequestType() == AutocompleteRequestType.CANVAS;
        boolean hasAttachedTabs = mModelList != null && !mModelList.getAttachedTabIds().isEmpty();

        boolean hasTabModelSelector = mTabModelSelectorSupplier.get() != null;
        // TODO(https://crbug.com/480976526): Control visibility as well.
        boolean tabsEnabled =
                hasTabModelSelector
                        && !(disableTabsForCanvas && isCanvasActive)
                        && (inputState == null
                                || !inputState.disabledInputTypes.contains(
                                        InputType.INPUT_TYPE_BROWSER_TAB));
        boolean imagesEnabled =
                inputState == null
                        || !inputState.disabledInputTypes.contains(InputType.INPUT_TYPE_LENS_IMAGE);
        boolean filesVisible =
                inputState != null
                        && inputState.allowedInputTypes.contains(InputType.INPUT_TYPE_LENS_FILE);
        boolean filesEnabled =
                inputState == null
                        || !inputState.disabledInputTypes.contains(InputType.INPUT_TYPE_LENS_FILE);
        // Drive button is visible if native allows it (server config, feature flag, and identity
        // are checked in InputStateModel) and the Drive picker is available on device.
        boolean driveVisible =
                inputState != null
                        && inputState.allowedInputTypes.contains(InputType.INPUT_TYPE_DRIVE)
                        && DriveFilePickerClient.getInstance().isAvailable(mContext, mProfile);
        boolean driveEnabled =
                inputState == null
                        || !inputState.disabledInputTypes.contains(InputType.INPUT_TYPE_DRIVE);
        mModel.set(FuseboxProperties.POPUP_ATTACH_CURRENT_TAB_ENABLED, tabsEnabled);
        mModel.set(
                FuseboxProperties.POPUP_ATTACH_TAB_PICKER_VISIBLE,
                !mIsDesktopPlatform && hasTabModelSelector);
        mModel.set(FuseboxProperties.POPUP_ATTACH_TAB_PICKER_ENABLED, tabsEnabled);
        mModel.set(FuseboxProperties.POPUP_RECENT_TABS_ENABLED, tabsEnabled);
        mModel.set(FuseboxProperties.POPUP_ATTACH_CAMERA_ENABLED, imagesEnabled);
        mModel.set(FuseboxProperties.POPUP_ATTACH_GALLERY_ENABLED, imagesEnabled);
        mModel.set(FuseboxProperties.POPUP_ATTACH_FILE_VISIBLE, filesVisible);
        mModel.set(FuseboxProperties.POPUP_ATTACH_FILE_ENABLED, filesEnabled);
        mModel.set(FuseboxProperties.POPUP_ATTACH_DRIVE_VISIBLE, driveVisible);
        mModel.set(FuseboxProperties.POPUP_ATTACH_DRIVE_ENABLED, driveEnabled);

        String toolHeaderText =
                inputState != null ? inputState.getToolsSectionConfig().getHeader() : "";
        mModel.set(FuseboxProperties.POPUP_TOOL_HEADER_TEXT, toolHeaderText);

        List<PopupButtonData> toolButtonDataList = new ArrayList<>();
        List<PopupButtonData> pinnedToolButtonDataList = new ArrayList<>();
        if (inputState != null) {
            if (!mIsDesktopPlatform) {
                (shouldPinToolButton(ToolMode.TOOL_MODE_UNSPECIFIED)
                                ? pinnedToolButtonDataList
                                : toolButtonDataList)
                        .add(createAiModeToolButtonData());
            }

            for (ToolConfig toolConfig : inputState.getToolConfigs()) {
                @ToolMode int toolMode = toolConfig.getToolValue();
                if (!inputState.isToolVisible(toolMode)) continue;

                String label = toolConfig.getMenuLabel();
                String tooltip = toolConfig.getMenuTooltip();
                int iconId =
                        toolConfig.hasIcon() && toolConfig.getIcon().hasIconId()
                                ? toolConfig.getIcon().getIconIdValue()
                                : FuseboxIconUtils.UNSPECIFIED_ICON_RESOURCE_ID;
                boolean selected =
                        mInput != null
                                && ToolModeUtils.getRequestTypeForToolMode(toolMode)
                                        == mInput.getRequestType();
                boolean enabled =
                        inputState.isToolEnabled(toolMode)
                                && (!disableTabsForCanvas
                                        || !hasAttachedTabs
                                        || toolMode != ToolMode.TOOL_MODE_CANVAS);

                PopupButtonData buttonData =
                        new PopupButtonData.Builder()
                                .setType(PopupButtonType.TOOL)
                                .setOnClicked(this::onDynamicButtonClicked)
                                .setText(label)
                                .setSubtext(getToolSubtext(toolMode, tooltip))
                                .setIconId(iconId)
                                .setEnabled(enabled)
                                .setSelected(selected)
                                .setProtoId(toolMode)
                                .setTooltip(tooltip)
                                .build();
                (shouldPinToolButton(toolMode) ? pinnedToolButtonDataList : toolButtonDataList)
                        .add(buttonData);
            }
        }

        boolean showSectionHeaders = !OmniboxFeatures.hasAccordion();
        boolean showTools = !toolButtonDataList.isEmpty();
        mModel.set(FuseboxProperties.POPUP_TOOL_DIVIDER_VISIBLE, showTools);
        mModel.set(
                FuseboxProperties.POPUP_TOOL_HEADER_VISIBLE,
                showTools && showSectionHeaders && !TextUtils.isEmpty(toolHeaderText));
        mModel.set(FuseboxProperties.POPUP_TOOL_BUTTON_DATA_LIST, toolButtonDataList);
        mModel.set(FuseboxProperties.POPUP_PINNED_TOOL_BUTTON_DATA_LIST, pinnedToolButtonDataList);
        boolean showPinnedSection = !pinnedToolButtonDataList.isEmpty();
        mModel.set(FuseboxProperties.POPUP_PINNED_SECTION_TOP_DIVIDER_VISIBLE, showPinnedSection);
        mModel.set(
                FuseboxProperties.POPUP_PINNED_SECTION_BOTTOM_DIVIDER_VISIBLE,
                showPinnedSection && !OmniboxFeatures.shouldShowBottomSheetPopup());

        List<PopupButtonData> modelButtonDataList = new ArrayList<>();
        if (inputState != null) {
            // inputState.activeModel stays set so the user's model resumes after leaving the tool.
            // Hide the selection checkmark while an incompatible tool is active.
            boolean modelSelectionAllowed = isModelSelectionAllowed(inputState);
            // InputState models an AI Mode request even during Search or SRP-routed implicit AI
            // Mode, so only show a selected model checkmark when actually fulfilling in AI Mode.
            boolean showActiveModel = isFulfillingInAim() && modelSelectionAllowed;
            for (ModelConfig modelConfig : inputState.getModelConfigs()) {
                int modelMode = modelConfig.getModelValue();
                if (inputState.isModelVisible(modelMode)) {
                    boolean selected = showActiveModel && inputState.activeModel == modelMode;
                    // TODO(crbug.com/584861500): Rely on inputState.isModelEnabled() alone once
                    // InputStateModel populates disabledModels for disable_active_model_selection
                    // and isModelEnabled() respects it.
                    boolean enabled = modelSelectionAllowed && inputState.isModelEnabled(modelMode);
                    String tooltip = modelConfig.getMenuTooltip();
                    int iconId =
                            modelConfig.hasIcon() && modelConfig.getIcon().hasIconId()
                                    ? modelConfig.getIcon().getIconIdValue()
                                    : FuseboxIconUtils.UNSPECIFIED_ICON_RESOURCE_ID;
                    modelButtonDataList.add(
                            new PopupButtonData.Builder()
                                    .setType(PopupButtonType.MODEL)
                                    .setOnClicked(this::onDynamicButtonClicked)
                                    .setText(modelConfig.getMenuLabel())
                                    .setIconId(iconId)
                                    .setEnabled(enabled)
                                    .setSelected(selected)
                                    .setProtoId(modelMode)
                                    .setTooltip(tooltip)
                                    .build());
                }
            }
        }
        boolean showModelPicker = modelButtonDataList.size() >= 2;
        mModel.set(FuseboxProperties.POPUP_MODEL_DIVIDER_VISIBLE, showModelPicker);
        mModel.set(
                FuseboxProperties.POPUP_MODEL_HEADER_VISIBLE,
                showModelPicker && showSectionHeaders);
        mModel.set(
                FuseboxProperties.POPUP_MODEL_HEADER_TEXT,
                inputState != null ? inputState.getModelSectionConfig().getHeader() : "");
        mModel.set(
                FuseboxProperties.POPUP_MODEL_BUTTON_DATA_LIST,
                showModelPicker ? modelButtonDataList : List.of());
    }

    private static boolean shouldPinToolButton(@ToolMode int toolMode) {
        if (!OmniboxFeatures.hasFuseboxPinnedSection()) {
            return false;
        }
        return switch (toolMode) {
            case ToolMode.TOOL_MODE_UNSPECIFIED, ToolMode.TOOL_MODE_GEMINI_PRO -> true;
            default -> false;
        };
    }

    private void updateAttachmentConfigs(@Nullable InputState inputState) {
        updateAttachmentLabels(inputState);
        updateAttachmentIcons(inputState);
    }

    private void updateAttachmentLabels(@Nullable InputState inputState) {
        mModel.set(
                FuseboxProperties.POPUP_ATTACH_CAMERA_TEXT,
                InputStateUtils.resolveInputMenuLabel(
                        mContext,
                        inputState,
                        InputSource.INPUT_SOURCE_CAMERA,
                        R.string.photo_picker_camera,
                        /* shouldRecordFallback= */ mModel.get(
                                FuseboxProperties.POPUP_ATTACH_CAMERA_VISIBLE)));
        mModel.set(
                FuseboxProperties.POPUP_ATTACH_GALLERY_TEXT,
                InputStateUtils.resolveInputMenuLabel(
                        mContext,
                        inputState,
                        InputSource.INPUT_SOURCE_GALLERY,
                        mIsDesktopPlatform
                                ? R.string.omnibox_navattach_add_images
                                : R.string.omnibox_navattach_gallery,
                        /* shouldRecordFallback= */ mModel.get(
                                FuseboxProperties.POPUP_ATTACH_GALLERY_VISIBLE)));
        mModel.set(
                FuseboxProperties.POPUP_ATTACH_FILE_TEXT,
                InputStateUtils.resolveInputMenuLabel(
                        mContext,
                        inputState,
                        InputSource.INPUT_SOURCE_FILE_PICKER,
                        mIsDesktopPlatform
                                ? R.string.omnibox_navattach_add_files
                                : R.string.omnibox_navattach_files,
                        /* shouldRecordFallback= */ mModel.get(
                                FuseboxProperties.POPUP_ATTACH_FILE_VISIBLE)));
        mModel.set(
                FuseboxProperties.POPUP_ATTACH_DRIVE_TEXT,
                InputStateUtils.resolveInputMenuLabel(
                        mContext,
                        inputState,
                        InputSource.INPUT_SOURCE_DRIVE,
                        mIsDesktopPlatform
                                ? R.string.ntp_compose_add_drive
                                : R.string.omnibox_navattach_drive,
                        /* shouldRecordFallback= */ mModel.get(
                                FuseboxProperties.POPUP_ATTACH_DRIVE_VISIBLE)));
    }

    private void updateAttachmentIcons(@Nullable InputState inputState) {
        mModel.set(
                FuseboxProperties.POPUP_ATTACH_CAMERA_ICON,
                InputStateUtils.resolveInputIconRes(
                        inputState,
                        InputSource.INPUT_SOURCE_CAMERA,
                        R.drawable.photo_camera_24dp,
                        /* shouldRecordFallback= */ mModel.get(
                                FuseboxProperties.POPUP_ATTACH_CAMERA_VISIBLE)));
        mModel.set(
                FuseboxProperties.POPUP_ATTACH_GALLERY_ICON,
                InputStateUtils.resolveInputIconRes(
                        inputState,
                        InputSource.INPUT_SOURCE_GALLERY,
                        R.drawable.add_photo_alternate_24dp,
                        /* shouldRecordFallback= */ mModel.get(
                                FuseboxProperties.POPUP_ATTACH_GALLERY_VISIBLE)));
        mModel.set(
                FuseboxProperties.POPUP_ATTACH_FILE_ICON,
                InputStateUtils.resolveInputIconRes(
                        inputState,
                        InputSource.INPUT_SOURCE_FILE_PICKER,
                        FuseboxIconUtils.getResIdForIconId(IconResourceIds.ATTACH_FILE),
                        /* shouldRecordFallback= */ mModel.get(
                                FuseboxProperties.POPUP_ATTACH_FILE_VISIBLE)));
        mModel.set(
                FuseboxProperties.POPUP_ATTACH_DRIVE_ICON,
                InputStateUtils.resolveInputIconRes(
                        inputState,
                        InputSource.INPUT_SOURCE_DRIVE,
                        R.drawable.gs_drive_vd_theme_24,
                        /* shouldRecordFallback= */ mModel.get(
                                FuseboxProperties.POPUP_ATTACH_DRIVE_VISIBLE)));
    }

    /**
     * Returns the {@link ToolConfig} describing {@code inputState.activeTool}, or null when the
     * server shipped none. An exact tool match always wins. Any image generation config is accepted
     * as a fallback for an image generation tool, since the server may describe the family with a
     * single config.
     */
    private static @Nullable ToolConfig getActiveToolConfig(InputState inputState) {
        if (inputState.activeTool == ToolMode.TOOL_MODE_UNSPECIFIED) {
            return null;
        }
        boolean activeIsImageGen = ToolModeUtils.isImageGenTool(inputState.activeTool);
        @Nullable ToolConfig imageGenFallback = null;
        for (ToolConfig toolConfig : inputState.getToolConfigs()) {
            if (toolConfig.getToolValue() == inputState.activeTool) {
                return toolConfig;
            }
            if (imageGenFallback == null
                    && activeIsImageGen
                    && ToolModeUtils.isImageGenTool(toolConfig.getToolValue())) {
                imageGenFallback = toolConfig;
            }
        }
        return imageGenFallback;
    }

    /**
     * Returns whether selecting a model is allowed while the active tool is selected. Returns true
     * unless the active tool specifies that it is not compatible with selectable models.
     */
    private static boolean isModelSelectionAllowed(InputState inputState) {
        ToolConfig toolConfig = getActiveToolConfig(inputState);
        return toolConfig == null || !toolConfig.getDisableActiveModelSelection();
    }

    private String getNavigateButtonContentDescription(@Nullable ToolConfig toolConfig) {
        if (ToolModeUtils.isConventionalRequest(mModel.get(FuseboxProperties.REQUEST_TYPE))) {
            return mContext.getString(R.string.acc_send_button_search_or_navigate);
        }
        if (toolConfig != null) {
            String chipLabel = toolConfig.getChipLabel().trim();
            if (!chipLabel.isEmpty()) {
                return chipLabel;
            }
        }
        return mContext.getString(R.string.acc_send_button_send_to_ai);
    }

    private static @IconResourceIds int getRequestTypeButtonIconId(
            @Nullable ToolConfig toolConfig) {
        if (toolConfig != null
                && toolConfig.getIcon().hasIconId()
                && toolConfig.getIcon().getIconIdValue()
                        != FuseboxIconUtils.UNSPECIFIED_ICON_RESOURCE_ID) {
            return toolConfig.getIcon().getIconIdValue();
        }
        return IconResourceIds.SEARCH_LOUPE_WITH_SPARKLE;
    }

    private String getRequestTypeButtonText(
            @ToolMode int activeTool, @Nullable ToolConfig toolConfig) {
        if (activeTool == ToolMode.TOOL_MODE_UNSPECIFIED) {
            return mContext.getString(R.string.ai_mode_entrypoint_label);
        }
        return toolConfig != null ? toolConfig.getChipLabel() : "";
    }

    private boolean trySetRequestType(@AutocompleteRequestType int requestType) {
        if (!isInInputSession()) return false;

        if (!hidePopup()) return false;
        if (mInput.getRequestType() == requestType) return false;

        mInput.setRequestType(requestType);
        return true;
    }

    private void onDynamicButtonClicked(PopupButtonData data) {
        if (!isInInputSession()) return;
        mPopupItemSelected = true;
        mNeedUnfocusOnCancel = false;
        if (data.type == PopupButtonType.MODEL) {
            FuseboxMetrics.notifyModelButtonSelected(
                    data.protoId, mInput.getRawPageClassification());
            setModelMode(data.protoId);
        } else if (data.type == PopupButtonType.TOOL) {
            if (data.selected) {
                activateSearchMode();
            } else {
                FuseboxMetrics.notifyToolButtonSelected(
                        data.protoId, mInput.getRawPageClassification());
                @AutocompleteRequestType
                int requestType = ToolModeUtils.getRequestTypeForToolMode(data.protoId);
                activateAiMode(requestType, AiModeActivationSource.TOOL_MENU);
            }
        }
    }

    private void setModelMode(@ModelMode int modelMode) {
        if (!isInInputSession()) return;

        if (!hidePopup()) return;

        maybeActivateAiMode(AiModeActivationSource.IMPLICIT);
        mInput.setModelMode(modelMode);
        // TODO(https://crbug.com/476434460): Consider replacing with wiring in session state.
        FuseboxMetrics.notifySetActiveModelSource(SetActiveModelSource.SET_FROM_MODEL_SELECTION);
        mComposeboxQueryControllerBridge.setActiveModel(modelMode);
    }

    private void onMoreOptionsClicked() {
        if (!isInInputSession()) return;
        boolean wasExpanded = mModel.get(FuseboxProperties.POPUP_ACCORDION_EXPANDED);
        boolean expanded = !wasExpanded;
        mModel.set(FuseboxProperties.POPUP_ACCORDION_EXPANDED, expanded);
        mMetrics.notifyAccordionToggled(expanded);
    }

    void selectFirstAttachment() {
        if (mSelectionController == null) return;
        mSelectionController.selectFirstItem();
    }

    void selectLastAttachment() {
        if (mSelectionController == null) return;
        mSelectionController.selectLastItem();
    }
}
