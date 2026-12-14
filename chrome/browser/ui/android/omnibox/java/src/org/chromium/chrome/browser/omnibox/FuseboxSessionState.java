// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.omnibox;

import android.content.Context;

import org.chromium.base.Callback;
import org.chromium.base.ResettersForTesting;
import org.chromium.base.UserData;
import org.chromium.base.supplier.MonotonicObservableSupplier;
import org.chromium.base.supplier.NonNullObservableSupplier;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.SettableNonNullObservableSupplier;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.omnibox.fusebox.ComposeboxQueryControllerBridge;
import org.chromium.chrome.browser.omnibox.fusebox.FuseboxAttachmentModelList;
import org.chromium.chrome.browser.omnibox.fusebox.FuseboxAttachmentModelList.FuseboxAttachmentChangeListener;
import org.chromium.chrome.browser.omnibox.fusebox.FuseboxMetrics;
import org.chromium.chrome.browser.omnibox.fusebox.FuseboxMetrics.SetActiveModelSource;
import org.chromium.chrome.browser.omnibox.suggestions.AutocompleteController;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.components.contextual_search.InputState;
import org.chromium.components.embedder_support.util.UrlConstants;
import org.chromium.components.embedder_support.util.UrlUtilities;
import org.chromium.components.metrics.OmniboxEventProtosIntDef.PageClassification;
import org.chromium.components.omnibox.AimModelsProtoIntDef.ModelMode;
import org.chromium.components.omnibox.AutocompleteInput;
import org.chromium.components.omnibox.AutocompleteInput.AutocompleteState;
import org.chromium.components.omnibox.AutocompleteRequestType;
import org.chromium.components.omnibox.OmniboxCapabilities;
import org.chromium.components.omnibox.OmniboxFeatures;
import org.chromium.components.omnibox.OmniboxFocusReason;
import org.chromium.components.omnibox.PageClassificationUtils;
import org.chromium.components.omnibox.TextSelection;
import org.chromium.components.omnibox.ToolModeProtoIntDef.ToolMode;
import org.chromium.components.omnibox.ToolModeUtils;
import org.chromium.content_public.browser.WebContents;
import org.chromium.url.GURL;

import java.util.Optional;

/**
 * Fusebox / Omnibox session state object. Captures controllers and state details needed to fulfill
 * or reconstruct the user input. This object is associated with a specific {@link Profile}.
 *
 * <p>Unlike {@link AutocompleteInput} - this class is permitted to hold heavier-weight,
 * non-serializable objects and external controllers required to fulfill navigation requests, in
 * addition to {@link AutocompleteInput}.
 *
 * <ul>
 *   <li>All FuseboxSessionState members should be considered `final` from the moment the session is
 *       fully activated to the moment the session is deactivated. The one exception is the page
 *       classification, URL and title of the {@link AutocompleteInput}, which are refreshed from
 *       the current page each time the session is activated, see {@link #activate}.
 *   <li>Consumers of FuseboxSessionState can cache individual fields of the FuseboxSessionState
 *       between beginInput() and endInput() for easier access to relevant controllers and data.
 *   <li>It is illegal to change reported instances or values once `onFullyActivated` callback has
 *       been emitted, except if the session is being deactivated.
 *   <li>If instances need to be changed for any reason, the caller must call endSession() and
 *       deactivate() first. Once updates are applied, the caller must activate()
 *       FuseboxSessionState and call beginInput() on appropriate consumers.
 * </ul>
 */
@NullMarked
public class FuseboxSessionState implements UserData {
    public static @Nullable Optional<FuseboxSessionState> sInstanceForTesting;

    private final FuseboxAttachmentChangeListener mFuseboxAttachmentChangeListener =
            new FuseboxAttachmentChangeListener() {
                @Override
                public void onAttachmentListChanged() {
                    FuseboxSessionState.this.onAttachmentListChanged();
                }
            };
    private final Callback<@AutocompleteRequestType Integer> mOnRequestTypeChanged =
            this::onRequestTypeChanged;
    private final Callback<InputState> mOnInputStateChanged = _ -> updateFulfillmentMode();
    private final SettableNonNullObservableSupplier<@FulfillmentMode Integer>
            mFulfillmentModeSupplier = ObservableSuppliers.createNonNull(FulfillmentMode.SRP);

    /**
     * Details about the user input in the Omnibox. Retained to allow session reconstruction, for
     * example when the user switches tabs.
     */
    private final AutocompleteInput mAutocompleteInput =
            new AutocompleteInput(OmniboxFocusReason.OMNIBOX_TAP);

    private @Nullable FuseboxMetrics mMetrics;
    protected @Nullable Profile mProfile;
    private @Nullable ComposeboxQueryControllerBridge mComposeBoxQueryControllerBridge;
    protected @Nullable AutocompleteController mAutocomplete;
    private @Nullable FuseboxAttachmentModelList mFuseboxAttachmentModelList;
    private @Nullable Callback<Profile> mPendingProfileCallback;
    private @Nullable MonotonicObservableSupplier<Profile> mProfileSupplier;
    private @Nullable WebContents mWebContents;
    private boolean mIsActive;
    private @AutocompleteRequestType int mLastRequestType = AutocompleteRequestType.SEARCH;

    /**
     * Retrieve the session state for the supplied Tab, or an ephemeral session state if no tab
     * exists.
     *
     * @param dataProvider The {@link LocationBarDataProvider} to retrieve the current tab from.
     * @return FuseboxSessionState appropriate for the supplied LocationBarDataProvider, or `null`
     *     if the UserData to host the persisted session state is not available.
     */
    public static @Nullable FuseboxSessionState from(LocationBarDataProvider dataProvider) {
        if (sInstanceForTesting != null) return sInstanceForTesting.orElse(null);
        return dataProvider.getFuseboxSessionState();
    }

    /**
     * Apply the page classification, URL and title of the current page to the given input.
     *
     * <p>Used when an input session is begun or activated, and when the tab navigates while the
     * session is active, so that the session keeps describing the page the tab shows. It must not
     * be refreshed while a session is being torn down by a navigation started from that session:
     * the current page may already be the navigation target, and session end metrics must be
     * attributed to the page the session was used on.
     *
     * @param input The {@link AutocompleteInput} to update.
     * @param dataProvider The {@link LocationBarDataProvider} describing the current page.
     */
    /* package */ static void applyPageMetadata(
            AutocompleteInput input, LocationBarDataProvider dataProvider) {
        input.setPageClassification(dataProvider.getPageClassification(/* prefetch= */ false));
        input.setPageUrl(dataProvider.getCurrentGurl());
        input.setPageTitle(dataProvider.getTitle());
    }

    /** Constructs a new, empty FuseboxSessionState. */
    public FuseboxSessionState() {
        mAutocompleteInput.getRequestTypeSupplier().addSyncObserver(mOnRequestTypeChanged);
    }

    /** Returns the WebContents of the contextual tasks WebUI associated with the fusebox. */
    public @Nullable WebContents getContextualTasksWebContents() {
        return mWebContents;
    }

    /** Returns the current {@link Profile} for this session. */
    public @Nullable Profile getProfile() {
        return mProfile;
    }

    /**
     * Marks the session as active.
     *
     * <p>When a session is marked as active, it will asynchronously acquire a {@link Profile} and
     * initialize all required session controllers. The caller may supply an optional {@link
     * Runnable} to be notified when the session is fully set up.
     *
     * <p>Activation applies the page classification, URL and title of the current page to the
     * session input, see {@link #applyPageMetadata}. Re-activating an already active session
     * applies them again, for example after the tab navigated in the background while the session
     * stayed active. Only this page metadata is refreshed on re-activation. The initial user text
     * and preview match URL, which are derived from the page URL below, are computed once on the
     * first activation and are left as they are. Callers restoring a retained session should
     * consult {@link #isInitialInputForOtherPage} first.
     *
     * @param context The context appropriate for the current Activity window.
     * @param webContents The WebContents of the contextual tasks WebUI.
     * @param profileSupplier The supplier for the {@link Profile} object.
     * @param dataProvider The {@link LocationBarDataProvider} describing the current page.
     * @param onFullyActivated Optional runnable to be invoked when the session is fully activated.
     */
    public void activate(
            Context context,
            @Nullable WebContents webContents,
            MonotonicObservableSupplier<Profile> profileSupplier,
            LocationBarDataProvider dataProvider,
            @Nullable Runnable onFullyActivated) {
        mWebContents = webContents;
        mProfileSupplier = profileSupplier;
        applyPageMetadata(mAutocompleteInput, dataProvider);
        if (mIsActive) {
            // This session is being re-activated. It has already been fully initialized so simply
            // emit the event.
            linkSessionControllers();
            if (onFullyActivated != null) onFullyActivated.run();
            return;
        }

        mIsActive = true;
        mAutocompleteInput.setUrlFocusTime(System.currentTimeMillis());

        // Use current URL if the Retention is active as the starting input.
        // On eligible LFF devices the Omnibox should, by default, present the
        // current page URL (if the URL is eligible for display).
        // Hub and Tab Search always start with an empty search box (see below), so the page URL
        // must not become their initial input either. Otherwise an empty search box would be
        // treated as text edited by the user (crbug.com/561860973).
        if (OmniboxCapabilities.hasDesktopExperience(context)
                && !PageClassificationUtils.isHubOrTabSearch(
                        mAutocompleteInput.getPageClassification())
                && UrlBarData.shouldShowUrl(
                        mAutocompleteInput.getPageUrl(), /* isOffTheRecord= */ false)) {
            GURL pageUrl = mAutocompleteInput.getPageUrl();
            String initialUserText = pageUrl.getSpec();
            // Roughly mirror UrlFormatter#formatUrlForDisplayOmitScheme().
            initialUserText = UrlUtilities.stripScheme(initialUserText);
            if (canStripTrailingSlash(pageUrl)) {
                initialUserText = UrlUtilities.stripTrailingSlash(initialUserText);
            }
            mAutocompleteInput.setPreviewMatchUrl(pageUrl);
            mAutocompleteInput.setInitialInput(initialUserText, pageUrl);
        } else {
            mAutocompleteInput.setPreviewMatchUrl(null);
            mAutocompleteInput.setInitialInput("", null);
        }

        // Apply the initial default value unless user text is already set.
        if (mAutocompleteInput.getUserText().isEmpty()
                && mAutocompleteInput.getPageClassification()
                        != PageClassification.ANDROID_SEARCH_WIDGET
                && mAutocompleteInput.getPageClassification()
                        != PageClassification.ANDROID_SHORTCUTS_WIDGET
                && !PageClassificationUtils.isHubOrTabSearch(
                        mAutocompleteInput.getPageClassification())) {
            mAutocompleteInput
                    .setUserText(mAutocompleteInput.getInitialUserText())
                    .setSelection(
                            OmniboxCapabilities.hasDesktopExperience(context)
                                    ? TextSelection.SELECT_ALL
                                    : TextSelection.SELECT_END);
        }

        // Stop here if we're already waiting for profile.
        // This makes sense in scenarios where session object goes through a full cycle
        // (active -> inactive -> active again) before Profile becomes available, to avoid
        // requesting multiple session controllers.
        if (mPendingProfileCallback != null) return;

        mPendingProfileCallback = p -> setUpSessionControllers(p, onFullyActivated);
        profileSupplier.addSyncObserverAndCallIfNonNull(mPendingProfileCallback);
    }

    /**
     * Marks the session as inactive.
     *
     * <p>When session is marked as inactive, the autocomplete input is reset.
     */
    public void deactivate() {
        if (!mIsActive) return;
        mIsActive = false;

        mAutocompleteInput.reset();
        mAutocompleteInput.setAutocompleteState(AutocompleteState.DISABLED);

        if (mProfileSupplier != null && mPendingProfileCallback != null) {
            mProfileSupplier.removeObserver(mPendingProfileCallback);
            mPendingProfileCallback = null;
        }

        tearDownSessionControllers();
        mWebContents = null;
    }

    /**
     * Set up session controllers for the supplied profile.
     *
     * @param profile The profile the session is activated for.
     * @param onFullyActivated Optional runnable to be invoked when the session is fully activated.
     */
    private void setUpSessionControllers(Profile profile, @Nullable Runnable onFullyActivated) {
        // Record the event that we're not waiting for profile anymore.
        if (mProfileSupplier != null && mPendingProfileCallback != null) {
            mProfileSupplier.removeObserver(mPendingProfileCallback);
            mPendingProfileCallback = null;
        }

        // If the session became inactive while we wait for the profile - don't accept the new
        // profile.
        if (!mIsActive) return;

        // The only valid transition is no profile -> profile. Must not create duplicate
        // controllers.
        assert (mProfile == null);
        mProfile = profile;

        createAutoComplete(profile);

        if (mComposeBoxQueryControllerBridge == null) {
            mComposeBoxQueryControllerBridge =
                    ComposeboxQueryControllerBridge.create(mProfile, mWebContents);
            if (mComposeBoxQueryControllerBridge != null) {
                // The request type may have been applied before the bridge existed (e.g. when the
                // NTP starts in AI Mode or a specific tool), so make sure native knows about it.
                if (isExplicitNtpAiModeStart(mAutocompleteInput)) {
                    mComposeBoxQueryControllerBridge.enterExplicitAimMode();
                }
                onRequestTypeChanged(mAutocompleteInput.getRequestType());
                mComposeBoxQueryControllerBridge
                        .getInputStateSupplier()
                        .addSyncObserverAndCallIfNonNull(mOnInputStateChanged);
            } else {
                // Re-evaluate post-native in case pre-native AIM read the default-off flag.
                updateFulfillmentMode();
            }
        }

        if (mComposeBoxQueryControllerBridge != null && mFuseboxAttachmentModelList == null) {
            // Composebox Controller may not be instantiated if locale or policies prohibit AIM.
            mMetrics = new FuseboxMetrics();
            // Create attachments list only if allowed.
            mFuseboxAttachmentModelList = new FuseboxAttachmentModelList();
            mFuseboxAttachmentModelList.setPageClassificationSupplier(
                    mAutocompleteInput::getRawPageClassification);
            mFuseboxAttachmentModelList.setComposeboxQueryControllerBridge(
                    mComposeBoxQueryControllerBridge);
            mFuseboxAttachmentModelList.addAttachmentChangeListener(
                    mFuseboxAttachmentChangeListener);
        }

        linkSessionControllers();
        if (onFullyActivated != null) onFullyActivated.run();
    }

    /**
     * Create the AutocompleteController for the session.
     *
     * @param profile The profile to create the controller for.
     */
    protected void createAutoComplete(Profile profile) {
        // AutocompleteController is currently a Profile-keyed instance and does not require
        // explicit destruction.
        mAutocomplete = AutocompleteController.getForProfile(profile);
    }

    @Override
    public void destroy() {
        // Do not `deactivate()` from here - if TabModel is destroyed before LocationBar is,
        // deactivate() resets AutocompleteInput, triggering Autocomplete refresh, causing a crash.
        // When destroying - there's no point in clearing up AutocompleteInput.
        tearDownSessionControllers();
        if (mProfileSupplier != null && mPendingProfileCallback != null) {
            mProfileSupplier.removeObserver(mPendingProfileCallback);
            mPendingProfileCallback = null;
        }
        mWebContents = null;
        mIsActive = false;
        mAutocompleteInput.getRequestTypeSupplier().removeObserver(mOnRequestTypeChanged);
    }

    /** Unlinks and destroys session controllers. */
    protected void tearDownSessionControllers() {
        unlinkSessionControllers();

        if (mFuseboxAttachmentModelList != null) {
            mFuseboxAttachmentModelList.removeAttachmentChangeListener(
                    mFuseboxAttachmentChangeListener);
            mFuseboxAttachmentModelList.destroy();
            mFuseboxAttachmentModelList = null;
        }

        if (mComposeBoxQueryControllerBridge != null) {
            mComposeBoxQueryControllerBridge
                    .getInputStateSupplier()
                    .removeObserver(mOnInputStateChanged);
            mComposeBoxQueryControllerBridge.destroy();
            mComposeBoxQueryControllerBridge = null;
        }

        mAutocomplete = null;
        mMetrics = null;
        mProfile = null;
        mProfileSupplier = null;
    }

    private void linkSessionControllers() {
        if (mAutocomplete == null) return;
        // Write <null> if there's no ComposeBox Bridge (intentional) to ensure decoupled session
        // when user jumps tabs.
        mAutocomplete.setComposeboxQueryControllerBridge(mComposeBoxQueryControllerBridge);
    }

    private void unlinkSessionControllers() {
        if (mAutocomplete == null) return;
        mAutocomplete.setComposeboxQueryControllerBridge(null);
    }

    private void onAttachmentListChanged() {
        // TODO(https://crbug.com/474616308): Check if possible to combine input and attachments as
        // FuseboxInput and remove.
        boolean hasAttachments =
                mFuseboxAttachmentModelList != null && !mFuseboxAttachmentModelList.isEmpty();
        mAutocompleteInput.setHasAttachments(hasAttachments);
    }

    private void onRequestTypeChanged(@AutocompleteRequestType int requestType) {
        @AutocompleteRequestType int previousRequestType = mLastRequestType;
        mLastRequestType = requestType;
        if (mComposeBoxQueryControllerBridge != null) {
            @ToolMode
            int toolMode =
                    ToolModeUtils.getToolModeForRequestType(
                            requestType, /* hasAttachments= */ false);
            mComposeBoxQueryControllerBridge.setActiveTool(toolMode);
        }
        if (mIsActive
                && ToolModeUtils.isAimRequest(previousRequestType)
                && !ToolModeUtils.isAimRequest(requestType)) {
            // Clear attachments before resetting the active model so native dynamic routing does
            // not re-latch AI Mode.
            if (mFuseboxAttachmentModelList != null) {
                mFuseboxAttachmentModelList.clear();
            }
            resetActiveModel();
        }
        updateFulfillmentMode();
    }

    private void resetActiveModel() {
        if (mComposeBoxQueryControllerBridge == null) return;
        InputState inputState = mComposeBoxQueryControllerBridge.getInputStateSupplier().get();
        @ModelMode int targetModel;
        boolean needsReset;
        if (OmniboxFeatures.isDynamicAimFulfillmentEnabled()) {
            targetModel = ModelMode.MODEL_MODE_UNSPECIFIED;
            needsReset =
                    inputState == null
                            || inputState.willFulfillInAim
                            || inputState.activeModel != targetModel
                            || mAutocompleteInput.getModelMode() != targetModel;
        } else {
            if (inputState == null) return;
            targetModel = inputState.defaultModel;
            @ModelMode int inputModel = mAutocompleteInput.getModelMode();
            needsReset =
                    inputState.activeModel != targetModel
                            || (inputModel != ModelMode.MODEL_MODE_UNSPECIFIED
                                    && inputModel != targetModel);
        }
        if (!needsReset) {
            FuseboxMetrics.notifySetActiveModelSource(
                    SetActiveModelSource.SKIPPED_FROM_ACTIVATE_SEARCH);
            return;
        }
        FuseboxMetrics.notifySetActiveModelSource(SetActiveModelSource.RESET_FROM_ACTIVATE_SEARCH);
        mAutocompleteInput.setModelMode(targetModel);
        mComposeBoxQueryControllerBridge.setActiveModel(targetModel);
    }

    private void updateFulfillmentMode() {
        mFulfillmentModeSupplier.set(computeFulfillmentMode());
    }

    private @FulfillmentMode int computeFulfillmentMode() {
        if (!ToolModeUtils.isAimRequest(mAutocompleteInput.getRequestType())) {
            return FulfillmentMode.SRP;
        }
        // MutableFlagWithSafeDefault is safe: defaults off pre-native, re-checked on profile load.
        if (!OmniboxFeatures.isDynamicAimFulfillmentEnabled()) {
            return FulfillmentMode.AIM;
        }
        if (mComposeBoxQueryControllerBridge == null) {
            return FulfillmentMode.SRP;
        }
        InputState inputState = mComposeBoxQueryControllerBridge.getInputStateSupplier().get();
        return inputState != null && inputState.willFulfillInAim
                ? FulfillmentMode.AIM
                : FulfillmentMode.SRP;
    }

    /** Returns whether the Fusebox session is active. */
    public boolean isSessionActive() {
        return mIsActive;
    }

    /**
     * Returns whether the retained input is the unedited initial text of a page other than the
     * supplied one.
     *
     * <p>The initial user text is derived from the page the session was first activated on, see
     * {@link #activate}. It is not authored by the user, so it is only meaningful for as long as
     * the tab shows that page. Text edited by the user is independent of the page and is never
     * reported here.
     *
     * @param pageUrl The URL of the page currently shown by the tab hosting this session.
     */
    boolean isInitialInputForOtherPage(GURL pageUrl) {
        GURL initialInputUrl = mAutocompleteInput.getInitialPreviewMatchUrl();
        boolean isFromOtherPage = initialInputUrl != null && !initialInputUrl.equals(pageUrl);
        boolean isUnedited =
                mAutocompleteInput.getUserText().equals(mAutocompleteInput.getInitialUserText());
        return mIsActive && isFromOtherPage && isUnedited;
    }

    /** Enters explicit AI Mode on the native controller when a session bridge is active. */
    void enterExplicitAimMode() {
        if (mComposeBoxQueryControllerBridge != null) {
            mComposeBoxQueryControllerBridge.enterExplicitAimMode();
        }
    }

    /**
     * Modifies this session input to have the values of {@code input}. If the native bridge is
     * already active and {@code input} starts from the NTP AI Mode button, notifies native before
     * copying {@code input} so routing updates ahead of request-type observers.
     *
     * @param input The {@link AutocompleteInput} values to apply to this session.
     */
    public void applyAutocompleteInput(AutocompleteInput input) {
        if (isExplicitNtpAiModeStart(input)) {
            enterExplicitAimMode();
        }
        mAutocompleteInput.copyFrom(input);
    }

    /** Returns the current {@link AutocompleteInput} for this session. */
    public AutocompleteInput getAutocompleteInput() {
        return mAutocompleteInput;
    }

    /** Returns the current {@link FuseboxMetrics} for this session. */
    public @Nullable FuseboxMetrics getMetrics() {
        return mMetrics;
    }

    /** Returns the current {@link ComposeboxQueryControllerBridge} for this session. */
    public @Nullable ComposeboxQueryControllerBridge getComposeboxQueryControllerBridge() {
        return mComposeBoxQueryControllerBridge;
    }

    /** Returns the current {@link AutocompleteController} for this session. */
    public @Nullable AutocompleteController getAutocompleteController() {
        return mAutocomplete;
    }

    /** Returns the current {@link FuseboxAttachmentModelList} for this session. */
    public @Nullable FuseboxAttachmentModelList getFuseboxAttachmentModelList() {
        return mFuseboxAttachmentModelList;
    }

    /**
     * Returns an observable supplier for the submit {@link FulfillmentMode} ({@link
     * FulfillmentMode#SRP} or {@link FulfillmentMode#AIM}). Unlike {@link
     * AutocompleteInput#getRequestType()}, which tracks the selected input mode or tool, this
     * reflects where the query will actually be fulfilled.
     */
    public NonNullObservableSupplier<@FulfillmentMode Integer> getFulfillmentModeSupplier() {
        return mFulfillmentModeSupplier;
    }

    /**
     * Returns whether {@code input} starts from the NTP AI Mode button rather than an implicit AI
     * Mode flow. Both checks are required: NTP Create Images pairs {@link
     * OmniboxFocusReason#NTP_AI_MODE} with {@link AutocompleteRequestType#IMAGE_GENERATION}, while
     * the NTP gallery chip and session restorations pair {@link AutocompleteRequestType#AI_MODE}
     * with other focus reasons.
     */
    private static boolean isExplicitNtpAiModeStart(AutocompleteInput input) {
        return input.getRequestType() == AutocompleteRequestType.AI_MODE
                && input.getFocusReason() == OmniboxFocusReason.NTP_AI_MODE;
    }

    private static boolean canStripTrailingSlash(GURL url) {
        return url.isValid()
                && !url.getScheme().equals(UrlConstants.FILE_SCHEME)
                && !url.getScheme().equals(UrlConstants.FILESYSTEM_SCHEME)
                && url.getQuery().isEmpty()
                && url.getRef().isEmpty()
                && url.getPath().equals("/");
    }

    /**
     * Directly specify FuseboxSessionState object to be used to conduct tests.
     *
     * <p>Avoids creating real objects where mocks are needed.
     */
    public static void setInstanceForTesting(@Nullable FuseboxSessionState state) {
        sInstanceForTesting = Optional.ofNullable(state);
        ResettersForTesting.register(FuseboxSessionState::resetInstanceForTesting);
    }

    /** Revert all overrides for testing. */
    public static void resetInstanceForTesting() {
        sInstanceForTesting = null;
    }
}
