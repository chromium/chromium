// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.omnibox.fusebox;

import android.annotation.SuppressLint;

import androidx.annotation.IntDef;
import androidx.annotation.VisibleForTesting;

import org.chromium.base.TimeUtils;
import org.chromium.base.metrics.RecordHistogram;
import org.chromium.base.metrics.UmaRecorderHolder;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.omnibox.fusebox.ImageFormatSniffer.ImageFormat;
import org.chromium.chrome.browser.omnibox.fusebox.PopupButtonData.PopupButtonType;
import org.chromium.components.browser_ui.util.ConversionUtils;
import org.chromium.components.contextual_search.ContextUploadErrorType;
import org.chromium.components.contextual_search.ContextUploadStatus;
import org.chromium.components.feature_engagement.EventConstants;
import org.chromium.components.feature_engagement.Tracker;
import org.chromium.components.metrics.OmniboxEventProtosIntDef.PageClassification;
import org.chromium.components.omnibox.AimModelsProtoIntDef.ModelMode;
import org.chromium.components.omnibox.AutocompleteRequestType;
import org.chromium.components.omnibox.InputSourceProtoIntDef.InputSource;
import org.chromium.components.omnibox.OmniboxFeatures;
import org.chromium.components.omnibox.ToolModeProtoIntDef.ToolMode;
import org.chromium.components.omnibox.ToolModeUtils;
import org.chromium.ui.base.MimeTypeUtils;
import org.chromium.ui.modelutil.PropertyModel;

import java.lang.annotation.ElementType;
import java.lang.annotation.Retention;
import java.lang.annotation.RetentionPolicy;
import java.lang.annotation.Target;
import java.util.Arrays;
import java.util.List;

public class FuseboxMetrics {
    private static final String ABANDONED_HISTOGRAM = "Omnibox.MobileFusebox.AttachmentAbandoned";
    private static final String FAILED_HISTOGRAM = "Omnibox.MobileFusebox.AttachmentFailed";
    private static final String SUCCEEDED_HISTOGRAM = "Omnibox.MobileFusebox.AttachmentSucceeded";

    @VisibleForTesting
    /* package */ static final String FILE_ATTACHMENT_SIZE_HISTOGRAM =
            "Omnibox.MobileFusebox.FileAttachmentSize";

    @VisibleForTesting
    /* package */ static final String ATTACHMENT_LOAD_OOM_HISTOGRAM =
            "Omnibox.MobileFusebox.AttachmentLoadOOM";

    @VisibleForTesting
    /* package */ static final String ATTACHMENT_C2PA_DETECTED_HISTOGRAM =
            "Lens.Composebox.ImageUpload.Java.C2paDetected";

    @VisibleForTesting
    /* package */ static final String ATTACHMENT_READ_RESULT_HISTOGRAM =
            "Omnibox.MobileFusebox.AttachmentReadResult";

    @VisibleForTesting
    /* package */ static final String ATTACHMENT_IMAGE_FORMAT_HISTOGRAM =
            "Omnibox.MobileFusebox.AttachmentImageFormat";

    @VisibleForTesting
    /* package */ static final String ATTACHMENT_IMAGE_FORMAT_MISMATCH_HISTOGRAM =
            "Omnibox.MobileFusebox.AttachmentImageFormatMismatch";

    @VisibleForTesting
    /* package */ static final String TAB_ATTACHMENT_EFFECTIVE_DURATION_HISTOGRAM =
            "Omnibox.MobileFusebox.TabAttachment.EffectiveDuration";

    @VisibleForTesting
    /* package */ static final String TAB_ATTACHMENT_START_FAILURE_REASON_HISTOGRAM =
            "Omnibox.MobileFusebox.TabAttachment.StartFailureReason";

    private static final String TOKEN_SEPARATOR = ".";

    @VisibleForTesting /* package */
    static final String FILE_ATTACHMENT_SIZE_LIMIT_CHECK_HISTOGRAM =
            "Omnibox.MobileFusebox.AttachmentSizeLimitCheck";

    @VisibleForTesting
    /* package */ static final String SET_ACTIVE_MODEL_SOURCE_HISTOGRAM =
            "Android.Omnibox.MobileFusebox.SetActiveModelSource";

    @VisibleForTesting
    /* package */ static final String REANCHOR_VIEWS_DURATION_HISTOGRAM =
            "Android.Omnibox.MobileFusebox.ReanchorViews.Duration";

    @VisibleForTesting
    static final String PICKER_OUTCOME_HISTOGRAM = "Omnibox.MobileFusebox.PickerOutcome";

    private static final String DRIVE_DOCUMENT_TYPE_HISTOGRAM =
            "Omnibox.MobileFusebox.Drive.DocumentType";
    private static final String ATTACHMENT_TYPE_AT_SUBMISSION_HISTOGRAM =
            "Omnibox.MobileFusebox.AttachmentTypeAtSubmission";

    @VisibleForTesting
    static final String TAB_ATTACHMENT_COUNT_AT_SUBMISSION_HISTOGRAM =
            "Omnibox.MobileFusebox.AttachmentCountAtSubmission.Tab";

    @VisibleForTesting
    static final String TAB_PICKER_TABS_ATTACHED_HISTOGRAM =
            "Omnibox.MobileFusebox.TabPickerTabsAttached";

    @VisibleForTesting
    static final String ATTACHMENT_ICON_FALLBACK_HISTOGRAM =
            "Omnibox.MobileFusebox.AttachmentIconFallback";

    @VisibleForTesting
    static final String ATTACHMENT_LABEL_FALLBACK_HISTOGRAM =
            "Omnibox.MobileFusebox.AttachmentLabelFallback";

    @VisibleForTesting
    static final String ATTACHMENT_UPLOAD_FAILED_HISTOGRAM =
            "Omnibox.MobileFusebox.AttachmentUploadFailed";

    @VisibleForTesting
    static final String ATTACHMENT_UPLOAD_SUCCEEDED_HISTOGRAM =
            "Omnibox.MobileFusebox.AttachmentUploadSucceeded";

    @VisibleForTesting
    static final String ATTACHMENTS_POPUP_BUTTON_CLICKED_IN_SESSION_HISTOGRAM =
            "Omnibox.MobileFusebox.AttachmentsPopupButtonClickedInSession";

    @VisibleForTesting
    static final String ATTACHMENTS_POPUP_ITEM_SELECTED_HISTOGRAM =
            "Omnibox.MobileFusebox.AttachmentsPopupItemSelected";

    @VisibleForTesting
    static final String CHIP_REMOVED_BY_USER_HISTOGRAM = "Omnibox.MobileFusebox.ChipRemovedByUser";

    @VisibleForTesting
    static final String ATTACHMENTS_POPUP_BUTTON_CLICKED_IN_SESSION_AFTER_IPH_HISTOGRAM =
            "Omnibox.MobileFusebox.AttachmentsPopupButtonClickedInSession.AfterIph";

    // LINT.IfChange(ToolMode)
    @VisibleForTesting /* package */ static final int TOOL_MODE_HISTOGRAM_BOUND = 13;
    // LINT.ThenChange(//tools/metrics/histograms/metadata/omnibox/enums.xml:OmniboxToolMode)
    // LINT.IfChange(ModelMode)
    @VisibleForTesting /* package */ static final int MODEL_MODE_HISTOGRAM_BOUND = 18;

    // LINT.ThenChange(//tools/metrics/histograms/metadata/omnibox/enums.xml:OmniboxModelMode)

    // LINT.IfChange(InputSource)
    @VisibleForTesting static final int INPUT_SOURCE_HISTOGRAM_BOUND = 8;

    // LINT.ThenChange(//tools/metrics/histograms/metadata/omnibox/enums.xml:OmniboxInputSource)

    // LINT.IfChange(SetActiveModelSource)
    @IntDef({
        SetActiveModelSource.RESET_FROM_ACTIVATE_SEARCH,
        SetActiveModelSource.SKIPPED_FROM_ACTIVATE_SEARCH,
        SetActiveModelSource.SET_FROM_MODEL_SELECTION,
        SetActiveModelSource.COUNT
    })
    @Retention(RetentionPolicy.SOURCE)
    @Target({ElementType.TYPE_USE})
    @NullMarked
    public @interface SetActiveModelSource {
        int RESET_FROM_ACTIVATE_SEARCH = 0;
        int SKIPPED_FROM_ACTIVATE_SEARCH = 1;
        int SET_FROM_MODEL_SELECTION = 2;
        int COUNT = 3;
    }

    // LINT.ThenChange(//tools/metrics/histograms/metadata/android/enums.xml:SetActiveModelSource)

    // LINT.IfChange(AiModeActivationSource)
    @IntDef({
        AiModeActivationSource.TOOL_MENU,
        AiModeActivationSource.DEDICATED_BUTTON,
        AiModeActivationSource.NTP_BUTTON,
        AiModeActivationSource.IMPLICIT,
        AiModeActivationSource.NTP_CREATE_IMAGE_BUTTON,
        AiModeActivationSource.NTP_GALLERY_BUTTON
    })
    @Retention(RetentionPolicy.SOURCE)
    @Target({ElementType.TYPE_USE})
    @NullMarked
    public @interface AiModeActivationSource {
        int TOOL_MENU = 0;
        int DEDICATED_BUTTON = 1;
        int NTP_BUTTON = 2;
        int IMPLICIT = 3;
        int NTP_CREATE_IMAGE_BUTTON = 4;
        int NTP_GALLERY_BUTTON = 5;
        int COUNT = 6;
    }

    // LINT.ThenChange(//tools/metrics/histograms/metadata/omnibox/enums.xml:AiModeActivationSource)

    // LINT.IfChange(FuseboxAttachmentButtonType)
    @IntDef({
        FuseboxAttachmentButtonType.CURRENT_TAB,
        FuseboxAttachmentButtonType.TAB_PICKER,
        FuseboxAttachmentButtonType.CAMERA,
        FuseboxAttachmentButtonType.GALLERY,
        FuseboxAttachmentButtonType.FILES,
        FuseboxAttachmentButtonType.CLIPBOARD,
        FuseboxAttachmentButtonType.SUGGESTED_TAB,
        FuseboxAttachmentButtonType.RECENT_TAB,
        FuseboxAttachmentButtonType.DRIVE_FILES,
        FuseboxAttachmentButtonType.COUNT
    })
    @Retention(RetentionPolicy.SOURCE)
    public @interface FuseboxAttachmentButtonType {
        int CURRENT_TAB = 0;
        int TAB_PICKER = 1;
        int CAMERA = 2;
        int GALLERY = 3;
        int FILES = 4;
        int CLIPBOARD = 5;
        int SUGGESTED_TAB = 6;
        int RECENT_TAB = 7;
        int DRIVE_FILES = 8;
        int COUNT = 9;
    }

    // LINT.ThenChange(//tools/metrics/histograms/metadata/omnibox/enums.xml:FuseboxAttachmentButtonType)

    // LINT.IfChange(FuseboxAttachmentSizeLimitCheck)
    @IntDef({
        FuseboxAttachmentSizeLimitCheck.UNDER_LIMIT_ON_METERED,
        FuseboxAttachmentSizeLimitCheck.UNDER_LIMIT_ON_UNMETERED,
        FuseboxAttachmentSizeLimitCheck.OVER_LIMIT_ON_METERED,
        FuseboxAttachmentSizeLimitCheck.OVER_LIMIT_ON_UNMETERED,
        FuseboxAttachmentSizeLimitCheck.COUNT
    })
    @Retention(RetentionPolicy.SOURCE)
    public @interface FuseboxAttachmentSizeLimitCheck {
        int UNDER_LIMIT_ON_METERED = 0;
        int UNDER_LIMIT_ON_UNMETERED = 1;
        int OVER_LIMIT_ON_METERED = 2;
        int OVER_LIMIT_ON_UNMETERED = 3;
        int COUNT = 4;
    }

    // LINT.ThenChange(//tools/metrics/histograms/metadata/omnibox/enums.xml:FuseboxAttachmentSizeLimitCheck)

    // LINT.IfChange(MobileFuseboxPickerOutcome)
    @IntDef({
        MobileFuseboxPickerOutcome.ATTACHMENT_ADDED,
        MobileFuseboxPickerOutcome.MANUAL_USER_EXIT,
        MobileFuseboxPickerOutcome.PERMISSION_DENIED,
        MobileFuseboxPickerOutcome.LOCAL_ERROR,
        MobileFuseboxPickerOutcome.COUNT
    })
    @Retention(RetentionPolicy.SOURCE)
    @Target({ElementType.TYPE_USE})
    @NullMarked
    public @interface MobileFuseboxPickerOutcome {
        int ATTACHMENT_ADDED = 0;
        int MANUAL_USER_EXIT = 1;
        int PERMISSION_DENIED = 2;
        int LOCAL_ERROR = 3;
        int COUNT = 4;
    }

    // LINT.ThenChange(//tools/metrics/histograms/metadata/omnibox/enums.xml:MobileFuseboxPickerOutcome)

    /** Why the Drive picker ended with {@link MobileFuseboxPickerOutcome#PERMISSION_DENIED}. */
    // LINT.IfChange(MobileFuseboxDrivePermissionDeniedReason)
    @IntDef({
        DrivePermissionDeniedReason.ACCOUNT_RESTRICTED,
        DrivePermissionDeniedReason.PAGE_NOT_SHOWN,
        DrivePermissionDeniedReason.PAGE_FAILED_AFTER_SHOWN,
        DrivePermissionDeniedReason.USER_CLOSED_AFTER_SHOWN,
        DrivePermissionDeniedReason.COUNT
    })
    @Retention(RetentionPolicy.SOURCE)
    @Target({ElementType.TYPE_USE})
    @NullMarked
    public @interface DrivePermissionDeniedReason {
        int ACCOUNT_RESTRICTED = 0;
        int PAGE_NOT_SHOWN = 1;
        int PAGE_FAILED_AFTER_SHOWN = 2;
        int USER_CLOSED_AFTER_SHOWN = 3;
        int COUNT = 4;
    }

    // LINT.ThenChange(//tools/metrics/histograms/metadata/omnibox/enums.xml:MobileFuseboxDrivePermissionDeniedReason)

    /** Slices for {@code Omnibox.MobileFusebox.PickerOutcome{AttachmentType}} in histograms.xml. */
    @IntDef({
        MobileFuseboxPickerAttachmentType.DRIVE,
        MobileFuseboxPickerAttachmentType.TABS,
    })
    @Retention(RetentionPolicy.SOURCE)
    @Target({ElementType.TYPE_USE})
    @NullMarked
    public @interface MobileFuseboxPickerAttachmentType {
        int DRIVE = 0;
        int TABS = 1;
    }

    /**
     * Which UI affordance opened the attachments popup for {@code
     * Omnibox.MobileFusebox.AttachmentsPopupItemSelected{Source}}.
     */
    @IntDef({
        AttachmentsPopupSource.OMNIBOX_PLUS_BUTTON,
        AttachmentsPopupSource.NTP_PLUS_BUTTON,
    })
    @Retention(RetentionPolicy.SOURCE)
    @Target({ElementType.TYPE_USE})
    @NullMarked
    @interface AttachmentsPopupSource {
        /** Opened via the '+' button inside the focused Omnibox / Fusebox. */
        int OMNIBOX_PLUS_BUTTON = 0;

        /** Auto-opened directly from an unfocused NTP '+' button. */
        int NTP_PLUS_BUTTON = 1;
    }

    // LINT.IfChange(MobileFuseboxChipType)
    @IntDef({
        MobileFuseboxChipType.ATTACHMENT,
        MobileFuseboxChipType.TOOL,
        MobileFuseboxChipType.COUNT,
    })
    @Retention(RetentionPolicy.SOURCE)
    @Target({ElementType.TYPE_USE})
    @NullMarked
    @interface MobileFuseboxChipType {
        int ATTACHMENT = 0;
        int TOOL = 1;
        int COUNT = 2;
    }

    // LINT.ThenChange(//tools/metrics/histograms/metadata/omnibox/enums.xml:MobileFuseboxChipType)

    // LINT.IfChange(MobileFuseboxDriveDocumentType)
    @IntDef({
        DriveDocumentType.OTHER,
        DriveDocumentType.DOCS,
        DriveDocumentType.SHEETS,
        DriveDocumentType.SLIDES,
        DriveDocumentType.PDF,
        DriveDocumentType.IMAGE,
        DriveDocumentType.VIDEO,
        DriveDocumentType.COUNT
    })
    @Retention(RetentionPolicy.SOURCE)
    @Target({ElementType.TYPE_USE})
    @NullMarked
    public @interface DriveDocumentType {
        int OTHER = 0;
        int DOCS = 1;
        int SHEETS = 2;
        int SLIDES = 3;
        int PDF = 4;
        int IMAGE = 5;
        int VIDEO = 6;
        int COUNT = 7;
    }

    // LINT.ThenChange(//tools/metrics/histograms/metadata/omnibox/enums.xml:MobileFuseboxDriveDocumentType)

    // LINT.IfChange(FuseboxTabAttachStartFailureReason)
    @IntDef({
        FuseboxTabAttachStartFailureReason.SESSION_UNAVAILABLE,
        FuseboxTabAttachStartFailureReason.ATTACHMENT_LIMIT_REACHED,
        FuseboxTabAttachStartFailureReason.FRESH_REQUIRED_TAB_NOT_LIVE,
        FuseboxTabAttachStartFailureReason.CACHE_UNAVAILABLE_TAB_NOT_LIVE,
        FuseboxTabAttachStartFailureReason.UPLOAD_REJECTED,
        FuseboxTabAttachStartFailureReason.COUNT
    })
    @Retention(RetentionPolicy.SOURCE)
    @Target({ElementType.TYPE_USE})
    @NullMarked
    public @interface FuseboxTabAttachStartFailureReason {
        int SESSION_UNAVAILABLE = 0;
        int ATTACHMENT_LIMIT_REACHED = 1;
        int FRESH_REQUIRED_TAB_NOT_LIVE = 2;
        int CACHE_UNAVAILABLE_TAB_NOT_LIVE = 3;
        int UPLOAD_REJECTED = 4;
        int COUNT = 5;
    }

    // LINT.ThenChange(//tools/metrics/histograms/metadata/omnibox/enums.xml:FuseboxTabAttachStartFailureReason)

    // LINT.IfChange(FuseboxAttachmentReadResult)
    @IntDef({
        FuseboxAttachmentReadResult.SUCCESS,
        FuseboxAttachmentReadResult.SUCCESS_AFTER_RETRY,
        FuseboxAttachmentReadResult.EMPTY,
        FuseboxAttachmentReadResult.SHORT_READ,
        FuseboxAttachmentReadResult.IO_ERROR,
        FuseboxAttachmentReadResult.OOM,
        FuseboxAttachmentReadResult.DECODE_FAILED,
        FuseboxAttachmentReadResult.PROVIDER_ERROR,
        FuseboxAttachmentReadResult.COUNT
    })
    @Retention(RetentionPolicy.SOURCE)
    @Target({ElementType.TYPE_USE})
    @NullMarked
    public @interface FuseboxAttachmentReadResult {
        /** Bytes were read in full on the first attempt. */
        int SUCCESS = 0;

        /** The first read was empty or short; the retry produced a complete payload. */
        int SUCCESS_AFTER_RETRY = 1;

        /** The content provider returned no stream or zero bytes, even after a retry. */
        int EMPTY = 2;

        /**
         * Fewer bytes were read than the provider-reported size, even after a retry. The payload is
         * still forwarded so that the decoder has the final say.
         */
        int SHORT_READ = 3;

        /** Reading the stream threw an IOException. */
        int IO_ERROR = 4;

        /** Reading the stream threw an OutOfMemoryError. */
        int OOM = 5;

        /** Bytes were read, but the platform image decoder could not decode them. */
        int DECODE_FAILED = 6;

        /**
         * ContentResolver threw a RuntimeException (e.g. SecurityException, IllegalStateException).
         */
        int PROVIDER_ERROR = 7;

        int COUNT = 8;
    }

    // LINT.ThenChange(//tools/metrics/histograms/metadata/omnibox/enums.xml:FuseboxAttachmentReadResult)

    private boolean mSessionStarted;
    private boolean mAttachmentsPopupButtonUsedInSession;
    private boolean mAccordionExpandedInSession;
    private boolean mPlusButtonIphShownInSession;
    private final boolean[] mAttachmentButtonsShownInSession =
            new boolean[FuseboxAttachmentButtonType.COUNT];
    private final boolean[] mAttachmentButtonsUsedInSession =
            new boolean[FuseboxAttachmentButtonType.COUNT];

    public static void notifyAiModeActivated(@AiModeActivationSource int aiModeActivationSource) {
        RecordHistogram.recordEnumeratedHistogram(
                "Omnibox.MobileFusebox.AiModeActivationSource",
                aiModeActivationSource,
                AiModeActivationSource.COUNT);
    }

    static void notifySetActiveModelSource(@SetActiveModelSource int source) {
        RecordHistogram.recordEnumeratedHistogram(
                SET_ACTIVE_MODEL_SOURCE_HISTOGRAM, source, SetActiveModelSource.COUNT);
    }

    static void recordReanchorViewsDuration(long startTime) {
        RecordHistogram.recordTimesHistogram(
                REANCHOR_VIEWS_DURATION_HISTOGRAM, TimeUtils.elapsedRealtimeMillis() - startTime);
    }

    static void notifyAttachmentSizeLimitCheck(@FuseboxAttachmentSizeLimitCheck int result) {
        RecordHistogram.recordEnumeratedHistogram(
                FILE_ATTACHMENT_SIZE_LIMIT_CHECK_HISTOGRAM,
                result,
                FuseboxAttachmentSizeLimitCheck.COUNT);
    }

    public void notifyAccordionToggled(boolean expanded) {
        RecordHistogram.recordBooleanHistogram("Omnibox.MobileFusebox.AccordionToggled", expanded);
        if (expanded) {
            mAccordionExpandedInSession = true;
        }
    }

    void notifyAttachmentsPopupToggled(boolean toShowPopup, PropertyModel model, Tracker tracker) {
        RecordHistogram.recordBooleanHistogram(
                "Omnibox.MobileFusebox.AttachmentsPopupToggled", toShowPopup);
        if (toShowPopup) {
            for (int buttonType = 0; buttonType < FuseboxAttachmentButtonType.COUNT; buttonType++) {
                if (isAttachmentButtonShown(model, buttonType)) {
                    notifyAttachmentButtonShown(buttonType);
                }
            }
            notifyToolButtonsShown(model.get(FuseboxProperties.POPUP_PINNED_TOOL_BUTTON_DATA_LIST));
            notifyToolButtonsShown(model.get(FuseboxProperties.POPUP_TOOL_BUTTON_DATA_LIST));
            List<PopupButtonData> popupButtons =
                    model.get(FuseboxProperties.POPUP_MODEL_BUTTON_DATA_LIST);
            if (popupButtons != null) {
                for (PopupButtonData buttonData : popupButtons) {
                    assert buttonData.type == PopupButtonType.MODEL;
                    RecordHistogram.recordEnumeratedHistogram(
                            "Omnibox.MobileFusebox.ModelButtonShown",
                            buttonData.protoId,
                            MODEL_MODE_HISTOGRAM_BOUND);
                }
            }
            tracker.notifyEvent(EventConstants.FUSEBOX_ATTACHMENT_POPUP_USED);
        }

        mAttachmentsPopupButtonUsedInSession = true;
    }

    void notifyAttachmentButtonShown(@FuseboxAttachmentButtonType int attachmentType) {
        RecordHistogram.recordEnumeratedHistogram(
                "Omnibox.MobileFusebox.AttachmentButtonShown",
                attachmentType,
                FuseboxAttachmentButtonType.COUNT);
        mAttachmentButtonsShownInSession[attachmentType] = true;
    }

    void notifyAttachmentButtonUsed(
            @FuseboxAttachmentButtonType int attachmentType,
            @PageClassification int pageClassification) {
        recordEnumeratedHistogramWithSurface(
                "Omnibox.MobileFusebox.AttachmentButtonUsed",
                attachmentType,
                FuseboxAttachmentButtonType.COUNT,
                pageClassification);
        mAttachmentButtonsUsedInSession[attachmentType] = true;
    }

    private static void notifyToolButtonsShown(@Nullable List<PopupButtonData> toolButtons) {
        if (toolButtons == null) return;
        for (PopupButtonData buttonData : toolButtons) {
            assert buttonData.type == PopupButtonType.TOOL;
            RecordHistogram.recordEnumeratedHistogram(
                    "Omnibox.MobileFusebox.ToolButtonShown",
                    buttonData.protoId,
                    TOOL_MODE_HISTOGRAM_BOUND);
        }
    }

    static void notifyToolButtonSelected(
            @ToolMode int toolMode, @PageClassification int pageClassification) {
        recordEnumeratedHistogramWithSurface(
                "Omnibox.MobileFusebox.ToolButtonSelected",
                toolMode,
                TOOL_MODE_HISTOGRAM_BOUND,
                pageClassification);
    }

    static void notifyModelButtonSelected(
            @ModelMode int modelMode, @PageClassification int pageClassification) {
        recordEnumeratedHistogramWithSurface(
                "Omnibox.MobileFusebox.ModelButtonSelected",
                modelMode,
                MODEL_MODE_HISTOGRAM_BOUND,
                pageClassification);
    }

    /** Records {@code sample} to the aggregate histogram and to its {@code Surface} slice. */
    private static void recordBooleanHistogramWithSurface(
            String histogramName, boolean sample, @PageClassification int pageClassification) {
        RecordHistogram.recordBooleanHistogram(histogramName, sample);
        RecordHistogram.recordBooleanHistogram(
                histogramName + TOKEN_SEPARATOR + getStringForSurface(pageClassification), sample);
    }

    /** Records {@code sample} to the aggregate histogram and to its {@code Surface} slice. */
    private static void recordEnumeratedHistogramWithSurface(
            String histogramName,
            int sample,
            int exclusiveMax,
            @PageClassification int pageClassification) {
        RecordHistogram.recordEnumeratedHistogram(histogramName, sample, exclusiveMax);
        RecordHistogram.recordEnumeratedHistogram(
                histogramName + TOKEN_SEPARATOR + getStringForSurface(pageClassification),
                sample,
                exclusiveMax);
    }

    static void notifyAttachmentIconFallback(@InputSource int inputSource) {
        RecordHistogram.recordEnumeratedHistogram(
                ATTACHMENT_ICON_FALLBACK_HISTOGRAM, inputSource, INPUT_SOURCE_HISTOGRAM_BOUND);
    }

    static void notifyAttachmentLabelFallback(@InputSource int inputSource) {
        RecordHistogram.recordEnumeratedHistogram(
                ATTACHMENT_LABEL_FALLBACK_HISTOGRAM, inputSource, INPUT_SOURCE_HISTOGRAM_BOUND);
    }

    /**
     * Records whether an item was selected in the attachments popup before it closed, both to the
     * unsliced aggregate histogram and to the source-specific slice.
     *
     * @param itemSelected Whether the user tapped an item in the popup before it closed.
     * @param source Which UI affordance opened the popup.
     */
    static void notifyAttachmentsPopupClosed(
            boolean itemSelected, @AttachmentsPopupSource int source) {
        RecordHistogram.recordBooleanHistogram(
                ATTACHMENTS_POPUP_ITEM_SELECTED_HISTOGRAM, itemSelected);
        RecordHistogram.recordBooleanHistogram(
                getAttachmentsPopupItemSelectedHistogram(source), itemSelected);
    }

    /** Records explicit user removal of a Fusebox chip. */
    static void recordChipRemovedByUser(@MobileFuseboxChipType int chipType) {
        RecordHistogram.recordEnumeratedHistogram(
                CHIP_REMOVED_BY_USER_HISTOGRAM, chipType, MobileFuseboxChipType.COUNT);
    }

    public void notifyPlusButtonIphShown() {
        mPlusButtonIphShownInSession = true;
    }

    void notifyOmniboxSessionStarted() {
        mSessionStarted = true;
    }

    void notifyOmniboxSessionEnded(
            boolean userDidNavigate,
            @PageClassification int pageClassification,
            @AutocompleteRequestType int autocompleteRequestType,
            @ModelMode int modelMode,
            @Nullable FuseboxAttachmentModelList modelList) {
        if (!mSessionStarted) return;
        if (userDidNavigate && modelList != null) {
            RecordHistogram.recordCount100Histogram(
                    TAB_ATTACHMENT_COUNT_AT_SUBMISSION_HISTOGRAM,
                    modelList.getAttachedTabIds().size());
            for (FuseboxAttachment attachment : modelList) {
                recordAttachmentTypeAtSubmission(attachment.buttonType, pageClassification);
            }
        }
        recordBooleanHistogramWithSurface(
                ATTACHMENTS_POPUP_BUTTON_CLICKED_IN_SESSION_HISTOGRAM,
                mAttachmentsPopupButtonUsedInSession,
                pageClassification);
        if (mPlusButtonIphShownInSession) {
            RecordHistogram.recordBooleanHistogram(
                    ATTACHMENTS_POPUP_BUTTON_CLICKED_IN_SESSION_AFTER_IPH_HISTOGRAM,
                    mAttachmentsPopupButtonUsedInSession);
        }
        if (mAttachmentsPopupButtonUsedInSession && OmniboxFeatures.hasAccordion()) {
            RecordHistogram.recordBooleanHistogram(
                    "Omnibox.MobileFusebox.AccordionExpandedInSession",
                    mAccordionExpandedInSession);
        }
        for (int attachmentType = 0;
                attachmentType < FuseboxAttachmentButtonType.COUNT;
                attachmentType++) {
            if (!mAttachmentButtonsShownInSession[attachmentType]) {
                continue;
            }
            // Suggested tabs are attached automatically, so their chip is never used as a button.
            if (attachmentType == FuseboxAttachmentButtonType.SUGGESTED_TAB) {
                continue;
            }
            RecordHistogram.recordBooleanHistogram(
                    "Omnibox.MobileFusebox.AttachmentButtonUsedInSession."
                            + getStringForAttachmentType(attachmentType),
                    mAttachmentButtonsUsedInSession[attachmentType]);
        }

        String requestTypeHistogram =
                userDidNavigate
                        ? "Omnibox.MobileFusebox.AutocompleteRequestTypeAtNavigation"
                        : "Omnibox.MobileFusebox.AutocompleteRequestTypeAtAbandon";
        String modelHistogram =
                userDidNavigate
                        ? "Omnibox.MobileFusebox.ModelAtNavigation"
                        : "Omnibox.MobileFusebox.ModelAtAbandon";
        recordEnumeratedHistogramWithSurface(
                requestTypeHistogram,
                autocompleteRequestType,
                AutocompleteRequestType.COUNT,
                pageClassification);
        if (ToolModeUtils.isAimRequest(autocompleteRequestType)) {
            recordEnumeratedHistogramWithSurface(
                    modelHistogram, modelMode, MODEL_MODE_HISTOGRAM_BOUND, pageClassification);
        }

        mSessionStarted = false;
        mAttachmentsPopupButtonUsedInSession = false;
        mAccordionExpandedInSession = false;
        mPlusButtonIphShownInSession = false;
        Arrays.fill(mAttachmentButtonsShownInSession, false);
        Arrays.fill(mAttachmentButtonsUsedInSession, false);
    }

    static void notifyAttachmentAbandoned(long startTime, @FuseboxAttachmentButtonType int type) {
        notifyAttachmentTime(startTime, type, ABANDONED_HISTOGRAM);
    }

    static void notifyAttachmentFailed(
            long startTime,
            @FuseboxAttachmentButtonType int type,
            @PageClassification int pageClassification) {
        notifyAttachmentTime(startTime, type, FAILED_HISTOGRAM);
        recordEnumeratedHistogramWithSurface(
                ATTACHMENT_UPLOAD_FAILED_HISTOGRAM,
                type,
                FuseboxAttachmentButtonType.COUNT,
                pageClassification);
    }

    static void notifyAttachmentSucceeded(
            long startTime,
            @FuseboxAttachmentButtonType int type,
            @PageClassification int pageClassification) {
        notifyAttachmentTime(startTime, type, SUCCEEDED_HISTOGRAM);
        recordEnumeratedHistogramWithSurface(
                ATTACHMENT_UPLOAD_SUCCEEDED_HISTOGRAM,
                type,
                FuseboxAttachmentButtonType.COUNT,
                pageClassification);
    }

    /**
     * Records the effective duration required to prepare and attach a tab from the Tab Picker.
     *
     * @param attachStartTimeMs The timestamp when attachment preparation began.
     * @param loadDurationMs The duration the tab spent loading on demand prior to attachment, or 0
     *     if the tab was already loaded.
     * @param isPartOfMultiTabSelection Whether the tab was one of several newly attached by one tab
     *     picker selection.
     */
    static void recordTabAttachmentEffectiveDuration(
            long attachStartTimeMs, long loadDurationMs, boolean isPartOfMultiTabSelection) {
        long attachDurationMs = TimeUtils.elapsedRealtimeMillis() - attachStartTimeMs;
        String suffix = isPartOfMultiTabSelection ? ".MultipleTabs" : ".SingleTab";
        RecordHistogram.recordMediumTimesHistogram(
                TAB_ATTACHMENT_EFFECTIVE_DURATION_HISTOGRAM + suffix,
                loadDurationMs + attachDurationMs);
    }

    static void notifyFileAttachmentSize(long sizeInBytes, @MimeTypeUtils.Type int fileType) {
        int sizeInKiB = (int) ConversionUtils.bytesToKilobytes(sizeInBytes);
        recordAttachmentSizeHistogram(FILE_ATTACHMENT_SIZE_HISTOGRAM, sizeInKiB);
        recordAttachmentSizeHistogram(getFileAttachmentSizeHistogram(fileType), sizeInKiB);
    }

    private static void recordAttachmentSizeHistogram(String histogramName, int sizeInKiB) {
        UmaRecorderHolder.get()
                .recordExponentialHistogram(histogramName, sizeInKiB, 100, 100000, 100);
    }

    static void recordContextUploadStatus(@ContextUploadStatus int status) {
        RecordHistogram.recordEnumeratedHistogram(
                "Omnibox.MobileFusebox.ContextUploadStatus",
                status,
                ContextUploadStatus.MAX_VALUE + 1);
    }

    static void recordContextUploadError(@ContextUploadErrorType int errorType) {
        RecordHistogram.recordEnumeratedHistogram(
                "Omnibox.MobileFusebox.ContextUploadError",
                errorType,
                ContextUploadErrorType.MAX_VALUE + 1);
    }

    static void recordAttachmentLoadOom(boolean oomOccurred, @MimeTypeUtils.Type int fileType) {
        RecordHistogram.recordBooleanHistogram(ATTACHMENT_LOAD_OOM_HISTOGRAM, oomOccurred);
        RecordHistogram.recordBooleanHistogram(
                getAttachmentLoadOomHistogram(fileType), oomOccurred);
    }

    static void recordAttachmentC2paDetected(boolean detected) {
        RecordHistogram.recordBooleanHistogram(ATTACHMENT_C2PA_DETECTED_HISTOGRAM, detected);
    }

    static void recordAttachmentImageFormat(@ImageFormat int format) {
        RecordHistogram.recordEnumeratedHistogram(
                ATTACHMENT_IMAGE_FORMAT_HISTOGRAM, format, ImageFormat.COUNT);
    }

    static void recordAttachmentImageFormatMismatch(boolean mismatch) {
        RecordHistogram.recordBooleanHistogram(
                ATTACHMENT_IMAGE_FORMAT_MISMATCH_HISTOGRAM, mismatch);
    }

    static void recordAttachmentReadResult(
            @FuseboxAttachmentReadResult int result, @MimeTypeUtils.Type int fileType) {
        RecordHistogram.recordEnumeratedHistogram(
                ATTACHMENT_READ_RESULT_HISTOGRAM, result, FuseboxAttachmentReadResult.COUNT);
        RecordHistogram.recordEnumeratedHistogram(
                getAttachmentReadResultHistogram(fileType),
                result,
                FuseboxAttachmentReadResult.COUNT);
    }

    @VisibleForTesting
    /* package */ static String getAttachmentReadResultHistogram(@MimeTypeUtils.Type int fileType) {
        return ATTACHMENT_READ_RESULT_HISTOGRAM
                + TOKEN_SEPARATOR
                + getHistogramExtensionForMimeType(fileType);
    }

    @VisibleForTesting
    /* package */ static String getAttachmentLoadOomHistogram(@MimeTypeUtils.Type int fileType) {
        return ATTACHMENT_LOAD_OOM_HISTOGRAM
                + TOKEN_SEPARATOR
                + getHistogramExtensionForMimeType(fileType);
    }

    // LINT.IfChange(getStringForAttachmentType)
    @SuppressLint("SwitchIntDef") // COUNT entry missing
    private static String getStringForAttachmentType(
            @FuseboxAttachmentButtonType int attachmentType) {
        return switch (attachmentType) {
            case FuseboxAttachmentButtonType.CURRENT_TAB -> "CurrentTab";
            case FuseboxAttachmentButtonType.TAB_PICKER -> "TabPicker";
            case FuseboxAttachmentButtonType.CAMERA -> "Camera";
            case FuseboxAttachmentButtonType.GALLERY -> "Gallery";
            case FuseboxAttachmentButtonType.FILES -> "Files";
            case FuseboxAttachmentButtonType.CLIPBOARD -> "Clipboard";
            case FuseboxAttachmentButtonType.SUGGESTED_TAB -> "SuggestedTab";
            case FuseboxAttachmentButtonType.RECENT_TAB -> "RecentTab";
            case FuseboxAttachmentButtonType.DRIVE_FILES -> "DriveFiles";
            default -> "";
        };
    }

    // LINT.ThenChange(//tools/metrics/histograms/metadata/omnibox/histograms.xml:FuseboxAttachmentButtonType,//tools/metrics/histograms/metadata/omnibox/histograms.xml:FuseboxTabAttachmentSource)

    @SuppressLint("SwitchIntDef")
    private static boolean isAttachmentButtonShown(
            PropertyModel model, @FuseboxAttachmentButtonType int attachmentType) {
        return switch (attachmentType) {
            case FuseboxAttachmentButtonType.CURRENT_TAB ->
                    model.get(FuseboxProperties.POPUP_ATTACH_CURRENT_TAB_VISIBLE);
            case FuseboxAttachmentButtonType.TAB_PICKER ->
                    model.get(FuseboxProperties.POPUP_ATTACH_TAB_PICKER_VISIBLE);
            case FuseboxAttachmentButtonType.CAMERA ->
                    model.get(FuseboxProperties.POPUP_ATTACH_CAMERA_VISIBLE);
            case FuseboxAttachmentButtonType.GALLERY ->
                    model.get(FuseboxProperties.POPUP_ATTACH_GALLERY_VISIBLE);
            case FuseboxAttachmentButtonType.FILES ->
                    model.get(FuseboxProperties.POPUP_ATTACH_FILE_VISIBLE);
            case FuseboxAttachmentButtonType.DRIVE_FILES ->
                    model.get(FuseboxProperties.POPUP_ATTACH_DRIVE_VISIBLE);
            case FuseboxAttachmentButtonType.RECENT_TAB ->
                    model.get(FuseboxProperties.POPUP_RECENT_TABS_HEADER_VISIBLE);
            default -> false;
        };
    }

    private static void notifyAttachmentTime(
            long startTime, @FuseboxAttachmentButtonType int type, String genericHistogram) {
        long duration = TimeUtils.elapsedRealtimeMillis() - startTime;
        RecordHistogram.recordMediumTimesHistogram(genericHistogram, duration);
        String typeHistogram = typeScopedHistogram(genericHistogram, type);
        RecordHistogram.recordMediumTimesHistogram(typeHistogram, duration);
    }

    private static String typeScopedHistogram(
            String baseHistogram, @FuseboxAttachmentButtonType int type) {
        return baseHistogram + TOKEN_SEPARATOR + getStringForAttachmentType(type);
    }

    /**
     * Records why a tab attachment attempt was rejected synchronously before capture or upload
     * started, both overall and split by the attachment source.
     */
    static void recordTabAttachStartFailure(
            @FuseboxTabAttachStartFailureReason int reason,
            @FuseboxAttachmentButtonType int buttonType) {
        RecordHistogram.recordEnumeratedHistogram(
                TAB_ATTACHMENT_START_FAILURE_REASON_HISTOGRAM,
                reason,
                FuseboxTabAttachStartFailureReason.COUNT);
        RecordHistogram.recordEnumeratedHistogram(
                typeScopedHistogram(TAB_ATTACHMENT_START_FAILURE_REASON_HISTOGRAM, buttonType),
                reason,
                FuseboxTabAttachStartFailureReason.COUNT);
    }

    // LINT.IfChange(getHistogramExtensionForMimeType)

    private static String getHistogramExtensionForMimeType(@MimeTypeUtils.Type int fileType) {
        return switch (fileType) {
            case MimeTypeUtils.Type.TEXT -> "Text";
            case MimeTypeUtils.Type.IMAGE -> "Image";
            case MimeTypeUtils.Type.AUDIO -> "Audio";
            case MimeTypeUtils.Type.VIDEO -> "Video";
            case MimeTypeUtils.Type.PDF -> "Pdf";
            default -> "Unknown";
        };
    }

    // LINT.ThenChange(//tools/metrics/histograms/metadata/omnibox/histograms.xml:FuseboxAttachmentFileType)

    @VisibleForTesting
    /* package */ static String getFileAttachmentSizeHistogram(@MimeTypeUtils.Type int fileType) {
        return FILE_ATTACHMENT_SIZE_HISTOGRAM
                + TOKEN_SEPARATOR
                + getHistogramExtensionForMimeType(fileType);
    }

    private static String getHistogramExtensionForPickerAttachmentType(
            @MobileFuseboxPickerAttachmentType int type) {
        return switch (type) {
            case MobileFuseboxPickerAttachmentType.DRIVE -> "Drive";
            case MobileFuseboxPickerAttachmentType.TABS -> "Tabs";
            default ->
                    throw new IllegalArgumentException(
                            "Unsupported picker attachment type: " + type);
        };
    }

    @VisibleForTesting
    static String getPickerOutcomeHistogram(@MobileFuseboxPickerAttachmentType int type) {
        return PICKER_OUTCOME_HISTOGRAM
                + TOKEN_SEPARATOR
                + getHistogramExtensionForPickerAttachmentType(type);
    }

    static void recordDrivePickerOutcome(@MobileFuseboxPickerOutcome int outcome) {
        recordPickerOutcome(MobileFuseboxPickerAttachmentType.DRIVE, outcome);
    }

    public static void recordDrivePermissionDeniedReason(@DrivePermissionDeniedReason int reason) {
        RecordHistogram.recordEnumeratedHistogram(
                "Omnibox.MobileFusebox.Drive.PermissionDeniedReason",
                reason,
                DrivePermissionDeniedReason.COUNT);
    }

    static void recordTabPickerOutcome(@MobileFuseboxPickerOutcome int outcome) {
        recordPickerOutcome(MobileFuseboxPickerAttachmentType.TABS, outcome);
    }

    static void recordTabPickerTabsAttached(int count) {
        RecordHistogram.recordCount100Histogram(TAB_PICKER_TABS_ATTACHED_HISTOGRAM, count);
    }

    private static void recordPickerOutcome(
            @MobileFuseboxPickerAttachmentType int type, @MobileFuseboxPickerOutcome int outcome) {
        RecordHistogram.recordEnumeratedHistogram(
                PICKER_OUTCOME_HISTOGRAM, outcome, MobileFuseboxPickerOutcome.COUNT);
        RecordHistogram.recordEnumeratedHistogram(
                getPickerOutcomeHistogram(type), outcome, MobileFuseboxPickerOutcome.COUNT);
    }

    static void recordDriveDocumentType(@Nullable String mimeType, @Nullable String fileName) {
        RecordHistogram.recordEnumeratedHistogram(
                DRIVE_DOCUMENT_TYPE_HISTOGRAM,
                DriveIconUtils.getDriveDocumentType(mimeType, fileName),
                DriveDocumentType.COUNT);
    }

    static void recordAttachmentTypeAtSubmission(
            @FuseboxAttachmentButtonType int type, @PageClassification int pageClassification) {
        recordEnumeratedHistogramWithSurface(
                ATTACHMENT_TYPE_AT_SUBMISSION_HISTOGRAM,
                type,
                FuseboxAttachmentButtonType.COUNT,
                pageClassification);
    }

    // LINT.IfChange(getStringForSurface)
    @SuppressLint("SwitchIntDef") // Non-Fusebox surfaces fall back to "Other".
    private static String getStringForSurface(@PageClassification int pageClassification) {
        return switch (pageClassification) {
            case PageClassification.INSTANT_NTP_WITH_OMNIBOX_AS_STARTING_FOCUS -> "NTP";
            case PageClassification.SEARCH_RESULT_PAGE_NO_SEARCH_TERM_REPLACEMENT -> "SRP";
            case PageClassification.ANDROID_SEARCH_WIDGET -> "SearchWidget";
            case PageClassification.ANDROID_SHORTCUTS_WIDGET -> "ShortcutsWidget";
            default -> "Other";
        };
    }

    // LINT.ThenChange(//tools/metrics/histograms/metadata/omnibox/histograms.xml:MobileFuseboxSurface)

    @VisibleForTesting
    static String getAttachmentsPopupItemSelectedHistogram(@AttachmentsPopupSource int source) {
        return ATTACHMENTS_POPUP_ITEM_SELECTED_HISTOGRAM
                + TOKEN_SEPARATOR
                + getStringForAttachmentsPopupSource(source);
    }

    // LINT.IfChange(getStringForAttachmentsPopupSource)
    private static String getStringForAttachmentsPopupSource(@AttachmentsPopupSource int source) {
        return switch (source) {
            case AttachmentsPopupSource.OMNIBOX_PLUS_BUTTON -> "OmniboxPlusButton";
            case AttachmentsPopupSource.NTP_PLUS_BUTTON -> "NTPPlusButton";
            default ->
                    throw new IllegalArgumentException(
                            "Unsupported attachments popup source: " + source);
        };
    }

    // LINT.ThenChange(//tools/metrics/histograms/metadata/omnibox/histograms.xml:MobileFuseboxAttachmentsPopupSource)
}
