// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.omnibox.fusebox;

import static com.google.common.truth.Truth.assertThat;

import static org.mockito.Mockito.doReturn;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;

import org.chromium.base.TimeUtils;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.omnibox.fusebox.FuseboxMetrics.AiModeActivationSource;
import org.chromium.chrome.browser.omnibox.fusebox.FuseboxMetrics.AttachmentsPopupSource;
import org.chromium.chrome.browser.omnibox.fusebox.FuseboxMetrics.DrivePermissionDeniedReason;
import org.chromium.chrome.browser.omnibox.fusebox.FuseboxMetrics.FuseboxAttachmentButtonType;
import org.chromium.chrome.browser.omnibox.fusebox.FuseboxMetrics.FuseboxAttachmentSizeLimitCheck;
import org.chromium.chrome.browser.omnibox.fusebox.FuseboxMetrics.MobileFuseboxChipType;
import org.chromium.chrome.browser.omnibox.fusebox.FuseboxMetrics.MobileFuseboxPickerAttachmentType;
import org.chromium.chrome.browser.omnibox.fusebox.FuseboxMetrics.MobileFuseboxPickerOutcome;
import org.chromium.chrome.browser.omnibox.fusebox.PopupButtonData.PopupButtonType;
import org.chromium.components.feature_engagement.Tracker;
import org.chromium.components.metrics.OmniboxEventProtosIntDef.PageClassification;
import org.chromium.components.omnibox.AimModelsProtoIntDef.ModelMode;
import org.chromium.components.omnibox.AutocompleteRequestType;
import org.chromium.components.omnibox.InputSourceProtoIntDef.InputSource;
import org.chromium.components.omnibox.OmniboxFeatures;
import org.chromium.components.omnibox.ToolModeProtoIntDef.ToolMode;
import org.chromium.ui.base.MimeTypeUtils;
import org.chromium.ui.modelutil.PropertyModel;

import java.util.Arrays;
import java.util.Collections;
import java.util.List;
import java.util.Set;

@RunWith(BaseRobolectricTestRunner.class)
public class FuseboxMetricsUnitTest {
    private static final String HISTOGRAM_PICKER_OUTCOME_DRIVE =
            FuseboxMetrics.getPickerOutcomeHistogram(MobileFuseboxPickerAttachmentType.DRIVE);
    private static final String HISTOGRAM_PICKER_OUTCOME_TABS =
            FuseboxMetrics.getPickerOutcomeHistogram(MobileFuseboxPickerAttachmentType.TABS);
    private static final String HISTOGRAM_POPUP_ITEM_SELECTED =
            FuseboxMetrics.ATTACHMENTS_POPUP_ITEM_SELECTED_HISTOGRAM;
    private static final String HISTOGRAM_POPUP_BUTTON_CLICKED_AFTER_IPH =
            FuseboxMetrics.ATTACHMENTS_POPUP_BUTTON_CLICKED_IN_SESSION_AFTER_IPH_HISTOGRAM;
    private static final String HISTOGRAM_POPUP_ITEM_SELECTED_NTP_PLUS_BUTTON =
            FuseboxMetrics.getAttachmentsPopupItemSelectedHistogram(
                    AttachmentsPopupSource.NTP_PLUS_BUTTON);
    private static final String HISTOGRAM_POPUP_ITEM_SELECTED_OMNIBOX_PLUS_BUTTON =
            FuseboxMetrics.getAttachmentsPopupItemSelectedHistogram(
                    AttachmentsPopupSource.OMNIBOX_PLUS_BUTTON);

    @Rule
    public final MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    private final PropertyModel mPropertyModel = new PropertyModel(FuseboxProperties.ALL_KEYS);
    @Mock private Tracker mTracker;
    @Mock private FuseboxAttachmentModelList mModelList;
    private FuseboxMetrics mMetrics;

    @Before
    public void setUp() {
        mMetrics = new FuseboxMetrics();
    }

    @Test
    public void testNotifyAiModeActivated() {
        var histogramWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Omnibox.MobileFusebox.AiModeActivationSource",
                        AiModeActivationSource.DEDICATED_BUTTON);
        FuseboxMetrics.notifyAiModeActivated(AiModeActivationSource.DEDICATED_BUTTON);
        histogramWatcher.assertExpected();

        histogramWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Omnibox.MobileFusebox.AiModeActivationSource",
                        AiModeActivationSource.TOOL_MENU);
        FuseboxMetrics.notifyAiModeActivated(AiModeActivationSource.TOOL_MENU);
        histogramWatcher.assertExpected();

        histogramWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Omnibox.MobileFusebox.AiModeActivationSource",
                        AiModeActivationSource.IMPLICIT);
        FuseboxMetrics.notifyAiModeActivated(AiModeActivationSource.IMPLICIT);
        histogramWatcher.assertExpected();
    }

    @Test
    public void testNotifyAttachmentSizeLimitCheck() {
        var histogramWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        FuseboxMetrics.FILE_ATTACHMENT_SIZE_LIMIT_CHECK_HISTOGRAM,
                        FuseboxAttachmentSizeLimitCheck.UNDER_LIMIT_ON_METERED);
        FuseboxMetrics.notifyAttachmentSizeLimitCheck(
                FuseboxAttachmentSizeLimitCheck.UNDER_LIMIT_ON_METERED);
        histogramWatcher.assertExpected();

        histogramWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        FuseboxMetrics.FILE_ATTACHMENT_SIZE_LIMIT_CHECK_HISTOGRAM,
                        FuseboxAttachmentSizeLimitCheck.UNDER_LIMIT_ON_UNMETERED);
        FuseboxMetrics.notifyAttachmentSizeLimitCheck(
                FuseboxAttachmentSizeLimitCheck.UNDER_LIMIT_ON_UNMETERED);
        histogramWatcher.assertExpected();

        histogramWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        FuseboxMetrics.FILE_ATTACHMENT_SIZE_LIMIT_CHECK_HISTOGRAM,
                        FuseboxAttachmentSizeLimitCheck.OVER_LIMIT_ON_METERED);
        FuseboxMetrics.notifyAttachmentSizeLimitCheck(
                FuseboxAttachmentSizeLimitCheck.OVER_LIMIT_ON_METERED);
        histogramWatcher.assertExpected();

        histogramWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        FuseboxMetrics.FILE_ATTACHMENT_SIZE_LIMIT_CHECK_HISTOGRAM,
                        FuseboxAttachmentSizeLimitCheck.OVER_LIMIT_ON_UNMETERED);
        FuseboxMetrics.notifyAttachmentSizeLimitCheck(
                FuseboxAttachmentSizeLimitCheck.OVER_LIMIT_ON_UNMETERED);
        histogramWatcher.assertExpected();
    }

    @Test
    public void testNotifyAccordionToggled() {
        var histogramWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Omnibox.MobileFusebox.AccordionToggled", true);
        mMetrics.notifyAccordionToggled(true);
        histogramWatcher.assertExpected();

        histogramWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Omnibox.MobileFusebox.AccordionToggled", false);
        mMetrics.notifyAccordionToggled(false);
        histogramWatcher.assertExpected();
    }

    @Test
    public void testNotifyAttachmentButtonUsed() {
        var histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                "Omnibox.MobileFusebox.AttachmentButtonUsed",
                                FuseboxAttachmentButtonType.CLIPBOARD)
                        .expectIntRecord(
                                "Omnibox.MobileFusebox.AttachmentButtonUsed.ShortcutsWidget",
                                FuseboxAttachmentButtonType.CLIPBOARD)
                        .build();

        mMetrics.notifyAttachmentButtonUsed(
                FuseboxAttachmentButtonType.CLIPBOARD, PageClassification.ANDROID_SHORTCUTS_WIDGET);

        histogramWatcher.assertExpected();
    }

    @Test
    public void testNotifyAttachmentButtonUsed_SearchWidget() {
        var histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                "Omnibox.MobileFusebox.AttachmentButtonUsed",
                                FuseboxAttachmentButtonType.CLIPBOARD)
                        .expectIntRecord(
                                "Omnibox.MobileFusebox.AttachmentButtonUsed.SearchWidget",
                                FuseboxAttachmentButtonType.CLIPBOARD)
                        .build();

        mMetrics.notifyAttachmentButtonUsed(
                FuseboxAttachmentButtonType.CLIPBOARD, PageClassification.ANDROID_SEARCH_WIDGET);

        histogramWatcher.assertExpected();
    }

    @Test
    public void testNotifyAttachmentFailed() {
        var histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectAnyRecord("Omnibox.MobileFusebox.AttachmentFailed")
                        .expectAnyRecord("Omnibox.MobileFusebox.AttachmentFailed.Gallery")
                        .expectIntRecord(
                                FuseboxMetrics.ATTACHMENT_UPLOAD_FAILED_HISTOGRAM,
                                FuseboxAttachmentButtonType.GALLERY)
                        .expectIntRecord(
                                FuseboxMetrics.ATTACHMENT_UPLOAD_FAILED_HISTOGRAM
                                        + ".ShortcutsWidget",
                                FuseboxAttachmentButtonType.GALLERY)
                        .build();

        FuseboxMetrics.notifyAttachmentFailed(
                /* startTime= */ 0L,
                FuseboxAttachmentButtonType.GALLERY,
                PageClassification.ANDROID_SHORTCUTS_WIDGET);

        histogramWatcher.assertExpected();
    }

    @Test
    public void testNotifyAttachmentSucceeded() {
        var histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectAnyRecord("Omnibox.MobileFusebox.AttachmentSucceeded")
                        .expectAnyRecord("Omnibox.MobileFusebox.AttachmentSucceeded.Gallery")
                        .expectIntRecord(
                                FuseboxMetrics.ATTACHMENT_UPLOAD_SUCCEEDED_HISTOGRAM,
                                FuseboxAttachmentButtonType.GALLERY)
                        .expectIntRecord(
                                FuseboxMetrics.ATTACHMENT_UPLOAD_SUCCEEDED_HISTOGRAM
                                        + ".ShortcutsWidget",
                                FuseboxAttachmentButtonType.GALLERY)
                        .build();

        FuseboxMetrics.notifyAttachmentSucceeded(
                /* startTime= */ 0L,
                FuseboxAttachmentButtonType.GALLERY,
                PageClassification.ANDROID_SHORTCUTS_WIDGET);

        histogramWatcher.assertExpected();
    }

    @Test
    public void testNotifyModelButtonSelected() {
        var histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                "Omnibox.MobileFusebox.ModelButtonSelected",
                                ModelMode.MODEL_MODE_GEMINI_PRO)
                        .expectIntRecord(
                                "Omnibox.MobileFusebox.ModelButtonSelected.ShortcutsWidget",
                                ModelMode.MODEL_MODE_GEMINI_PRO)
                        .build();

        FuseboxMetrics.notifyModelButtonSelected(
                ModelMode.MODEL_MODE_GEMINI_PRO, PageClassification.ANDROID_SHORTCUTS_WIDGET);

        histogramWatcher.assertExpected();
    }

    @Test
    public void testNotifyToolButtonSelected() {
        var histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                "Omnibox.MobileFusebox.ToolButtonSelected",
                                ToolMode.TOOL_MODE_IMAGE_GEN)
                        .expectIntRecord(
                                "Omnibox.MobileFusebox.ToolButtonSelected.ShortcutsWidget",
                                ToolMode.TOOL_MODE_IMAGE_GEN)
                        .build();

        FuseboxMetrics.notifyToolButtonSelected(
                ToolMode.TOOL_MODE_IMAGE_GEN, PageClassification.ANDROID_SHORTCUTS_WIDGET);

        histogramWatcher.assertExpected();
    }

    @Test
    public void testNotifyAttachmentIconFallback() {
        HistogramWatcher histogramWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        FuseboxMetrics.ATTACHMENT_ICON_FALLBACK_HISTOGRAM,
                        InputSource.INPUT_SOURCE_CAMERA);

        FuseboxMetrics.notifyAttachmentIconFallback(InputSource.INPUT_SOURCE_CAMERA);

        histogramWatcher.assertExpected();
    }

    @Test
    public void testRecordTabPickerTabsAttached() {
        int attachedCount = 2;
        var histogramWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        FuseboxMetrics.TAB_PICKER_TABS_ATTACHED_HISTOGRAM, attachedCount);

        FuseboxMetrics.recordTabPickerTabsAttached(attachedCount);

        histogramWatcher.assertExpected();
    }

    @Test
    public void testNotifyAttachmentLabelFallback() {
        HistogramWatcher histogramWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        FuseboxMetrics.ATTACHMENT_LABEL_FALLBACK_HISTOGRAM,
                        InputSource.INPUT_SOURCE_DRIVE);

        FuseboxMetrics.notifyAttachmentLabelFallback(InputSource.INPUT_SOURCE_DRIVE);

        histogramWatcher.assertExpected();
    }

    @Test
    public void testToolModeHistogramBound() {
        // When this test fails, it means the proto added a new tool mode, and
        // TOOL_MODE_HISTOGRAM_BOUND needs to be updated.
        assertThat(ToolMode.MAX_VALUE).isLessThan(FuseboxMetrics.TOOL_MODE_HISTOGRAM_BOUND);
    }

    @Test
    public void testModelModeHistogramBound() {
        // When this test fails, it means the proto added a new model mode, and
        // MODEL_MODE_HISTOGRAM_BOUND needs to be updated.
        assertThat(ModelMode.MAX_VALUE).isLessThan(FuseboxMetrics.MODEL_MODE_HISTOGRAM_BOUND);
    }

    @Test
    public void testInputSourceHistogramBound() {
        // When this test fails, it means the proto added a new input source, and
        // INPUT_SOURCE_HISTOGRAM_BOUND needs to be updated.
        assertThat(InputSource.MAX_VALUE).isLessThan(FuseboxMetrics.INPUT_SOURCE_HISTOGRAM_BOUND);
    }

    @Test
    public void testNotifyAttachmentsPopupToggled_ShowPopup_WithModelButtons() {
        PopupButtonData data1 =
                new PopupButtonData.Builder()
                        .setText("Pro")
                        .setType(PopupButtonType.MODEL)
                        .setProtoId(ModelMode.MODEL_MODE_GEMINI_PRO)
                        .build();
        PopupButtonData data2 =
                new PopupButtonData.Builder()
                        .setText("Flash")
                        .setType(PopupButtonType.MODEL)
                        .setProtoId(ModelMode.MODEL_MODE_GEMINI_PRO_AUTOROUTE)
                        .build();
        mPropertyModel.set(
                FuseboxProperties.POPUP_MODEL_BUTTON_DATA_LIST, Arrays.asList(data1, data2));

        HistogramWatcher histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectBooleanRecord("Omnibox.MobileFusebox.AttachmentsPopupToggled", true)
                        .expectIntRecord(
                                "Omnibox.MobileFusebox.ModelButtonShown",
                                ModelMode.MODEL_MODE_GEMINI_PRO)
                        .expectIntRecord(
                                "Omnibox.MobileFusebox.ModelButtonShown",
                                ModelMode.MODEL_MODE_GEMINI_PRO_AUTOROUTE)
                        .build();

        mMetrics.notifyAttachmentsPopupToggled(/* toShowPopup= */ true, mPropertyModel, mTracker);

        histogramWatcher.assertExpected();
    }

    @Test
    public void testNotifyAttachmentsPopupToggled_ShowPopup_AllButtonsVisible() {
        mPropertyModel.set(FuseboxProperties.POPUP_ATTACH_CAMERA_VISIBLE, true);
        mPropertyModel.set(FuseboxProperties.POPUP_ATTACH_GALLERY_VISIBLE, true);
        mPropertyModel.set(FuseboxProperties.POPUP_ATTACH_CURRENT_TAB_VISIBLE, true);
        mPropertyModel.set(FuseboxProperties.POPUP_ATTACH_TAB_PICKER_VISIBLE, true);
        mPropertyModel.set(FuseboxProperties.POPUP_ATTACH_FILE_VISIBLE, true);
        mPropertyModel.set(FuseboxProperties.POPUP_ATTACH_DRIVE_VISIBLE, true);

        var histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectBooleanRecord("Omnibox.MobileFusebox.AttachmentsPopupToggled", true)
                        .expectIntRecord(
                                "Omnibox.MobileFusebox.AttachmentButtonShown",
                                FuseboxAttachmentButtonType.CAMERA)
                        .expectIntRecord(
                                "Omnibox.MobileFusebox.AttachmentButtonShown",
                                FuseboxAttachmentButtonType.GALLERY)
                        .expectIntRecord(
                                "Omnibox.MobileFusebox.AttachmentButtonShown",
                                FuseboxAttachmentButtonType.TAB_PICKER)
                        .expectIntRecord(
                                "Omnibox.MobileFusebox.AttachmentButtonShown",
                                FuseboxAttachmentButtonType.CURRENT_TAB)
                        .expectIntRecord(
                                "Omnibox.MobileFusebox.AttachmentButtonShown",
                                FuseboxAttachmentButtonType.FILES)
                        .expectIntRecord(
                                "Omnibox.MobileFusebox.AttachmentButtonShown",
                                FuseboxAttachmentButtonType.DRIVE_FILES)
                        .build();

        mMetrics.notifyAttachmentsPopupToggled(/* toShowPopup= */ true, mPropertyModel, mTracker);

        histogramWatcher.assertExpected();
    }

    @Test
    public void testNotifyAttachmentsPopupToggled_ShowPopup_ToolButtonsVisible() {
        PopupButtonData dataAi =
                new PopupButtonData.Builder()
                        .setText("AI Mode")
                        .setType(PopupButtonType.TOOL)
                        .setProtoId(ToolMode.TOOL_MODE_UNSPECIFIED)
                        .build();
        PopupButtonData dataImage =
                new PopupButtonData.Builder()
                        .setText("Create Image")
                        .setType(PopupButtonType.TOOL)
                        .setProtoId(ToolMode.TOOL_MODE_IMAGE_GEN)
                        .build();
        PopupButtonData dataDeep =
                new PopupButtonData.Builder()
                        .setText("Deep Search")
                        .setType(PopupButtonType.TOOL)
                        .setProtoId(ToolMode.TOOL_MODE_DEEP_SEARCH)
                        .build();
        mPropertyModel.set(
                FuseboxProperties.POPUP_TOOL_BUTTON_DATA_LIST,
                Arrays.asList(dataAi, dataImage, dataDeep));

        var histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectBooleanRecord("Omnibox.MobileFusebox.AttachmentsPopupToggled", true)
                        .expectIntRecord(
                                "Omnibox.MobileFusebox.ToolButtonShown",
                                ToolMode.TOOL_MODE_UNSPECIFIED)
                        .expectIntRecord(
                                "Omnibox.MobileFusebox.ToolButtonShown",
                                ToolMode.TOOL_MODE_IMAGE_GEN)
                        .expectIntRecord(
                                "Omnibox.MobileFusebox.ToolButtonShown",
                                ToolMode.TOOL_MODE_DEEP_SEARCH)
                        .build();

        mMetrics.notifyAttachmentsPopupToggled(/* toShowPopup= */ true, mPropertyModel, mTracker);

        histogramWatcher.assertExpected();
    }

    @Test
    public void testNotifyAttachmentsPopupToggled_ShowPopup_PinnedToolButtonsVisible() {
        PopupButtonData pinnedAi =
                new PopupButtonData.Builder()
                        .setText("AI Mode")
                        .setType(PopupButtonType.TOOL)
                        .setProtoId(ToolMode.TOOL_MODE_UNSPECIFIED)
                        .build();
        PopupButtonData pinnedPtm =
                new PopupButtonData.Builder()
                        .setText("PTM")
                        .setType(PopupButtonType.TOOL)
                        .setProtoId(ToolMode.TOOL_MODE_GEMINI_PRO)
                        .build();
        mPropertyModel.set(
                FuseboxProperties.POPUP_PINNED_TOOL_BUTTON_DATA_LIST, List.of(pinnedAi, pinnedPtm));

        HistogramWatcher histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectBooleanRecord("Omnibox.MobileFusebox.AttachmentsPopupToggled", true)
                        .expectIntRecord(
                                "Omnibox.MobileFusebox.ToolButtonShown",
                                ToolMode.TOOL_MODE_UNSPECIFIED)
                        .expectIntRecord(
                                "Omnibox.MobileFusebox.ToolButtonShown",
                                ToolMode.TOOL_MODE_GEMINI_PRO)
                        .build();

        mMetrics.notifyAttachmentsPopupToggled(/* toShowPopup= */ true, mPropertyModel, mTracker);

        histogramWatcher.assertExpected();
    }

    @Test
    public void testNotifyAttachmentsPopupToggled_HidePopup() {
        var histogramWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Omnibox.MobileFusebox.AttachmentsPopupToggled", false);

        // When hiding the popup, no other metrics should be recorded.
        mMetrics.notifyAttachmentsPopupToggled(/* toShowPopup= */ false, mPropertyModel, mTracker);

        histogramWatcher.assertExpected();
    }

    @Test
    public void testNotifyAttachmentsPopupClosed_ItemSelected() {
        var histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectBooleanRecord(HISTOGRAM_POPUP_ITEM_SELECTED, true)
                        .expectBooleanRecord(
                                HISTOGRAM_POPUP_ITEM_SELECTED_OMNIBOX_PLUS_BUTTON, true)
                        .expectNoRecords(HISTOGRAM_POPUP_ITEM_SELECTED_NTP_PLUS_BUTTON)
                        .build();

        FuseboxMetrics.notifyAttachmentsPopupClosed(
                /* itemSelected= */ true, AttachmentsPopupSource.OMNIBOX_PLUS_BUTTON);

        histogramWatcher.assertExpected();
    }

    @Test
    public void testNotifyAttachmentsPopupClosed_NoItemSelected() {
        var histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectBooleanRecord(HISTOGRAM_POPUP_ITEM_SELECTED, false)
                        .expectBooleanRecord(
                                HISTOGRAM_POPUP_ITEM_SELECTED_OMNIBOX_PLUS_BUTTON, false)
                        .expectNoRecords(HISTOGRAM_POPUP_ITEM_SELECTED_NTP_PLUS_BUTTON)
                        .build();

        FuseboxMetrics.notifyAttachmentsPopupClosed(
                /* itemSelected= */ false, AttachmentsPopupSource.OMNIBOX_PLUS_BUTTON);

        histogramWatcher.assertExpected();
    }

    @Test
    public void testNotifyAttachmentsPopupClosed_NtpPlusButton() {
        var histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectBooleanRecord(HISTOGRAM_POPUP_ITEM_SELECTED, true)
                        .expectBooleanRecord(HISTOGRAM_POPUP_ITEM_SELECTED_NTP_PLUS_BUTTON, true)
                        .expectNoRecords(HISTOGRAM_POPUP_ITEM_SELECTED_OMNIBOX_PLUS_BUTTON)
                        .build();

        FuseboxMetrics.notifyAttachmentsPopupClosed(
                /* itemSelected= */ true, AttachmentsPopupSource.NTP_PLUS_BUTTON);

        histogramWatcher.assertExpected();
    }

    @Test
    public void testNotifyOmniboxSessionEnded_SessionStarted_Navigation_NoAttachments() {
        mMetrics.notifyOmniboxSessionStarted();

        var histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectBooleanRecord(
                                "Omnibox.MobileFusebox.AttachmentsPopupButtonClickedInSession",
                                false)
                        .expectIntRecord(
                                "Omnibox.MobileFusebox.AutocompleteRequestTypeAtNavigation",
                                AutocompleteRequestType.SEARCH)
                        .expectIntRecord(
                                "Omnibox.MobileFusebox.AutocompleteRequestTypeAtNavigation.Other",
                                AutocompleteRequestType.SEARCH)
                        .expectNoRecords(
                                FuseboxMetrics.TAB_ATTACHMENT_COUNT_AT_SUBMISSION_HISTOGRAM)
                        // No attachment button usage/shown metrics should be recorded.
                        .build();

        mMetrics.notifyOmniboxSessionEnded(
                true,
                PageClassification.OTHER,
                AutocompleteRequestType.SEARCH,
                ModelMode.MODEL_MODE_GEMINI_REGULAR,
                /* modelList= */ null);

        histogramWatcher.assertExpected();
    }

    @Test
    public void testNotifyOmniboxSessionEnded_SessionStarted_Navigation_AimRequest() {
        mMetrics.notifyOmniboxSessionStarted();

        var histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectBooleanRecord(
                                FuseboxMetrics.ATTACHMENTS_POPUP_BUTTON_CLICKED_IN_SESSION_HISTOGRAM,
                                false)
                        .expectBooleanRecord(
                                FuseboxMetrics.ATTACHMENTS_POPUP_BUTTON_CLICKED_IN_SESSION_HISTOGRAM
                                        + ".ShortcutsWidget",
                                false)
                        .expectNoRecords(
                                FuseboxMetrics.ATTACHMENTS_POPUP_BUTTON_CLICKED_IN_SESSION_HISTOGRAM
                                        + ".Other")
                        .expectIntRecord(
                                "Omnibox.MobileFusebox.AutocompleteRequestTypeAtNavigation",
                                AutocompleteRequestType.AI_MODE)
                        .expectIntRecord(
                                "Omnibox.MobileFusebox.AutocompleteRequestTypeAtNavigation"
                                        + ".ShortcutsWidget",
                                AutocompleteRequestType.AI_MODE)
                        .expectIntRecord(
                                "Omnibox.MobileFusebox.ModelAtNavigation",
                                ModelMode.MODEL_MODE_GEMINI_REGULAR)
                        .expectIntRecord(
                                "Omnibox.MobileFusebox.ModelAtNavigation.ShortcutsWidget",
                                ModelMode.MODEL_MODE_GEMINI_REGULAR)
                        .build();

        mMetrics.notifyOmniboxSessionEnded(
                true,
                PageClassification.ANDROID_SHORTCUTS_WIDGET,
                AutocompleteRequestType.AI_MODE,
                ModelMode.MODEL_MODE_GEMINI_REGULAR,
                /* modelList= */ null);

        histogramWatcher.assertExpected();
    }

    @Test
    public void testNotifyOmniboxSessionEnded_SessionStarted_Abandon_AttachmentsUsed() {
        mMetrics.notifyOmniboxSessionStarted();

        mPropertyModel.set(FuseboxProperties.POPUP_ATTACH_CAMERA_VISIBLE, true);
        mPropertyModel.set(FuseboxProperties.POPUP_ATTACH_GALLERY_VISIBLE, true);
        mPropertyModel.set(FuseboxProperties.POPUP_ATTACH_CURRENT_TAB_VISIBLE, true);
        mPropertyModel.set(FuseboxProperties.POPUP_ATTACH_TAB_PICKER_VISIBLE, true);
        mPropertyModel.set(FuseboxProperties.POPUP_ATTACH_FILE_VISIBLE, true);

        var histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectBooleanRecord("Omnibox.MobileFusebox.AttachmentsPopupToggled", true)
                        .expectIntRecord(
                                "Omnibox.MobileFusebox.AttachmentButtonShown",
                                FuseboxAttachmentButtonType.CURRENT_TAB)
                        .expectIntRecord(
                                "Omnibox.MobileFusebox.AttachmentButtonShown",
                                FuseboxAttachmentButtonType.TAB_PICKER)
                        .expectIntRecord(
                                "Omnibox.MobileFusebox.AttachmentButtonShown",
                                FuseboxAttachmentButtonType.CAMERA)
                        .expectIntRecord(
                                "Omnibox.MobileFusebox.AttachmentButtonShown",
                                FuseboxAttachmentButtonType.GALLERY)
                        .expectIntRecord(
                                "Omnibox.MobileFusebox.AttachmentButtonShown",
                                FuseboxAttachmentButtonType.FILES)
                        .expectIntRecord(
                                "Omnibox.MobileFusebox.AttachmentButtonShown",
                                FuseboxAttachmentButtonType.SUGGESTED_TAB)
                        .expectIntRecord(
                                "Omnibox.MobileFusebox.AttachmentButtonUsed",
                                FuseboxAttachmentButtonType.CAMERA)
                        .expectIntRecord(
                                "Omnibox.MobileFusebox.AttachmentButtonUsed",
                                FuseboxAttachmentButtonType.TAB_PICKER)
                        .expectIntRecord(
                                "Omnibox.MobileFusebox.AttachmentButtonUsed",
                                FuseboxAttachmentButtonType.SUGGESTED_TAB)

                        // Session End Metrics:
                        .expectBooleanRecord(
                                FuseboxMetrics.ATTACHMENTS_POPUP_BUTTON_CLICKED_IN_SESSION_HISTOGRAM,
                                true)
                        .expectBooleanRecord(
                                FuseboxMetrics.ATTACHMENTS_POPUP_BUTTON_CLICKED_IN_SESSION_HISTOGRAM
                                        + ".SRP",
                                true)
                        .expectBooleanRecord(
                                "Omnibox.MobileFusebox.AttachmentButtonUsedInSession.CurrentTab",
                                false)
                        .expectBooleanRecord(
                                "Omnibox.MobileFusebox.AttachmentButtonUsedInSession.TabPicker",
                                true)
                        .expectBooleanRecord(
                                "Omnibox.MobileFusebox.AttachmentButtonUsedInSession.Camera", true)
                        .expectBooleanRecord(
                                "Omnibox.MobileFusebox.AttachmentButtonUsedInSession.Gallery",
                                false)
                        .expectBooleanRecord(
                                "Omnibox.MobileFusebox.AttachmentButtonUsedInSession.Files", false)
                        .expectNoRecords(
                                "Omnibox.MobileFusebox.AttachmentButtonUsedInSession.SuggestedTab")
                        .expectIntRecord(
                                "Omnibox.MobileFusebox.AutocompleteRequestTypeAtAbandon",
                                AutocompleteRequestType.AI_MODE)
                        .expectIntRecord(
                                "Omnibox.MobileFusebox.AutocompleteRequestTypeAtAbandon.SRP",
                                AutocompleteRequestType.AI_MODE)
                        .expectIntRecord(
                                "Omnibox.MobileFusebox.ModelAtAbandon",
                                ModelMode.MODEL_MODE_GEMINI_PRO)
                        .build();

        mMetrics.notifyAttachmentsPopupToggled(/* toShowPopup= */ true, mPropertyModel, mTracker);

        mMetrics.notifyAttachmentButtonUsed(
                FuseboxAttachmentButtonType.CAMERA,
                PageClassification.SEARCH_RESULT_PAGE_NO_SEARCH_TERM_REPLACEMENT);
        mMetrics.notifyAttachmentButtonUsed(
                FuseboxAttachmentButtonType.TAB_PICKER,
                PageClassification.SEARCH_RESULT_PAGE_NO_SEARCH_TERM_REPLACEMENT);
        mMetrics.notifyAttachmentButtonShown(FuseboxAttachmentButtonType.SUGGESTED_TAB);
        mMetrics.notifyAttachmentButtonUsed(
                FuseboxAttachmentButtonType.SUGGESTED_TAB,
                PageClassification.SEARCH_RESULT_PAGE_NO_SEARCH_TERM_REPLACEMENT);

        mMetrics.notifyOmniboxSessionEnded(
                false,
                PageClassification.SEARCH_RESULT_PAGE_NO_SEARCH_TERM_REPLACEMENT,
                AutocompleteRequestType.AI_MODE,
                ModelMode.MODEL_MODE_GEMINI_PRO,
                /* modelList= */ null);

        histogramWatcher.assertExpected();
    }

    @Test
    public void testNotifyFileAttachmentSize() {
        var baseHistogram = FuseboxMetrics.FILE_ATTACHMENT_SIZE_HISTOGRAM;

        var histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(baseHistogram, 10)
                        .expectIntRecord(
                                FuseboxMetrics.getFileAttachmentSizeHistogram(
                                        MimeTypeUtils.Type.IMAGE),
                                10)
                        .expectIntRecord(baseHistogram, 20)
                        .expectIntRecord(
                                FuseboxMetrics.getFileAttachmentSizeHistogram(
                                        MimeTypeUtils.Type.PDF),
                                20)
                        .expectIntRecord(baseHistogram, 30)
                        .expectIntRecord(
                                FuseboxMetrics.getFileAttachmentSizeHistogram(
                                        MimeTypeUtils.Type.TEXT),
                                30)
                        .expectIntRecord(baseHistogram, 40)
                        .expectIntRecord(
                                FuseboxMetrics.getFileAttachmentSizeHistogram(
                                        MimeTypeUtils.Type.AUDIO),
                                40)
                        .expectIntRecord(baseHistogram, 50)
                        .expectIntRecord(
                                FuseboxMetrics.getFileAttachmentSizeHistogram(
                                        MimeTypeUtils.Type.VIDEO),
                                50)
                        .expectIntRecord(baseHistogram, 60)
                        .expectIntRecord(
                                FuseboxMetrics.getFileAttachmentSizeHistogram(
                                        MimeTypeUtils.Type.UNKNOWN),
                                60)
                        .build();

        FuseboxMetrics.notifyFileAttachmentSize(
                /* sizeInBytes= */ 10 * 1024, MimeTypeUtils.Type.IMAGE);
        FuseboxMetrics.notifyFileAttachmentSize(
                /* sizeInBytes= */ 20 * 1024, MimeTypeUtils.Type.PDF);
        FuseboxMetrics.notifyFileAttachmentSize(
                /* sizeInBytes= */ 30 * 1024, MimeTypeUtils.Type.TEXT);
        FuseboxMetrics.notifyFileAttachmentSize(
                /* sizeInBytes= */ 40 * 1024, MimeTypeUtils.Type.AUDIO);
        FuseboxMetrics.notifyFileAttachmentSize(
                /* sizeInBytes= */ 50 * 1024, MimeTypeUtils.Type.VIDEO);
        FuseboxMetrics.notifyFileAttachmentSize(
                /* sizeInBytes= */ 60 * 1024, MimeTypeUtils.Type.UNKNOWN);

        histogramWatcher.assertExpected();
    }

    @Test
    public void testRecordAttachmentLoadOom() {
        var baseHistogram = FuseboxMetrics.ATTACHMENT_LOAD_OOM_HISTOGRAM;
        var histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectBooleanRecord(baseHistogram, true)
                        .expectBooleanRecord(
                                FuseboxMetrics.getAttachmentLoadOomHistogram(
                                        MimeTypeUtils.Type.IMAGE),
                                true)
                        .expectBooleanRecord(baseHistogram, false)
                        .expectBooleanRecord(
                                FuseboxMetrics.getAttachmentLoadOomHistogram(
                                        MimeTypeUtils.Type.TEXT),
                                false)
                        .build();

        FuseboxMetrics.recordAttachmentLoadOom(/* oomOccurred= */ true, MimeTypeUtils.Type.IMAGE);
        FuseboxMetrics.recordAttachmentLoadOom(/* oomOccurred= */ false, MimeTypeUtils.Type.TEXT);

        histogramWatcher.assertExpected();
    }

    @Test
    public void testNotifyOmniboxSessionEnded_AccordionShown_Expanded() {
        OmniboxFeatures.setUseAccordionForTesting(true);
        mMetrics.notifyOmniboxSessionStarted();
        mMetrics.notifyAttachmentsPopupToggled(true, mPropertyModel, mTracker);
        mMetrics.notifyAccordionToggled(true);

        var watcher =
                HistogramWatcher.newBuilder()
                        .expectBooleanRecord(
                                "Omnibox.MobileFusebox.AccordionExpandedInSession", true)
                        .expectBooleanRecord(
                                "Omnibox.MobileFusebox.AttachmentsPopupButtonClickedInSession",
                                true)
                        .build();

        mMetrics.notifyOmniboxSessionEnded(
                true,
                PageClassification.OTHER,
                AutocompleteRequestType.SEARCH,
                ModelMode.MODEL_MODE_GEMINI_REGULAR,
                /* modelList= */ null);
        watcher.assertExpected();
    }

    @Test
    public void testNotifyOmniboxSessionEnded_AccordionShown_NotExpanded() {
        OmniboxFeatures.setUseAccordionForTesting(true);
        mMetrics.notifyOmniboxSessionStarted();
        mMetrics.notifyAttachmentsPopupToggled(true, mPropertyModel, mTracker);

        var watcher =
                HistogramWatcher.newBuilder()
                        .expectBooleanRecord(
                                "Omnibox.MobileFusebox.AccordionExpandedInSession", false)
                        .expectBooleanRecord(
                                "Omnibox.MobileFusebox.AttachmentsPopupButtonClickedInSession",
                                true)
                        .build();

        mMetrics.notifyOmniboxSessionEnded(
                true,
                PageClassification.OTHER,
                AutocompleteRequestType.SEARCH,
                ModelMode.MODEL_MODE_GEMINI_REGULAR,
                /* modelList= */ null);
        watcher.assertExpected();
    }

    @Test
    public void testNotifyOmniboxSessionEnded_PopupNotOpened_NoRecord() {
        OmniboxFeatures.setUseAccordionForTesting(true);
        mMetrics.notifyOmniboxSessionStarted();

        var watcher =
                HistogramWatcher.newBuilder()
                        .expectNoRecords("Omnibox.MobileFusebox.AccordionExpandedInSession")
                        .expectBooleanRecord(
                                "Omnibox.MobileFusebox.AttachmentsPopupButtonClickedInSession",
                                false)
                        .build();

        mMetrics.notifyOmniboxSessionEnded(
                true,
                PageClassification.OTHER,
                AutocompleteRequestType.SEARCH,
                ModelMode.MODEL_MODE_GEMINI_REGULAR,
                /* modelList= */ null);
        watcher.assertExpected();
    }

    @Test
    public void testNotifyOmniboxSessionEnded_AccordionDisabled_NoRecord() {
        OmniboxFeatures.setUseAccordionForTesting(false);
        mMetrics.notifyOmniboxSessionStarted();
        mMetrics.notifyAttachmentsPopupToggled(true, mPropertyModel, mTracker);

        var watcher =
                HistogramWatcher.newBuilder()
                        .expectNoRecords("Omnibox.MobileFusebox.AccordionExpandedInSession")
                        .expectBooleanRecord(
                                "Omnibox.MobileFusebox.AttachmentsPopupButtonClickedInSession",
                                true)
                        .build();

        mMetrics.notifyOmniboxSessionEnded(
                true,
                PageClassification.OTHER,
                AutocompleteRequestType.SEARCH,
                ModelMode.MODEL_MODE_GEMINI_REGULAR,
                /* modelList= */ null);
        watcher.assertExpected();
    }

    @Test
    public void testRecordTabAttachmentEffectiveDuration_SingleTab() {
        var watcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                FuseboxMetrics.TAB_ATTACHMENT_EFFECTIVE_DURATION_HISTOGRAM
                                        + ".SingleTab",
                                1500)
                        .expectNoRecords(
                                FuseboxMetrics.TAB_ATTACHMENT_EFFECTIVE_DURATION_HISTOGRAM
                                        + ".MultipleTabs")
                        .build();

        long startTime = TimeUtils.elapsedRealtimeMillis() - 500;
        FuseboxMetrics.recordTabAttachmentEffectiveDuration(
                startTime, /* loadDurationMs= */ 1000, /* isPartOfMultiTabSelection= */ false);
        watcher.assertExpected();
    }

    @Test
    public void testRecordTabAttachmentEffectiveDuration_MultipleTabs() {
        var watcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                FuseboxMetrics.TAB_ATTACHMENT_EFFECTIVE_DURATION_HISTOGRAM
                                        + ".MultipleTabs",
                                2500)
                        .expectNoRecords(
                                FuseboxMetrics.TAB_ATTACHMENT_EFFECTIVE_DURATION_HISTOGRAM
                                        + ".SingleTab")
                        .build();

        long startTime = TimeUtils.elapsedRealtimeMillis() - 1000;
        FuseboxMetrics.recordTabAttachmentEffectiveDuration(
                startTime, /* loadDurationMs= */ 1500, /* isPartOfMultiTabSelection= */ true);
        watcher.assertExpected();
    }

    @Test
    public void testRecordDrivePickerOutcome() {
        var watcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                FuseboxMetrics.PICKER_OUTCOME_HISTOGRAM,
                                MobileFuseboxPickerOutcome.PERMISSION_DENIED)
                        .expectIntRecord(
                                HISTOGRAM_PICKER_OUTCOME_DRIVE,
                                MobileFuseboxPickerOutcome.PERMISSION_DENIED)
                        .build();

        FuseboxMetrics.recordDrivePickerOutcome(MobileFuseboxPickerOutcome.PERMISSION_DENIED);
        watcher.assertExpected();
    }

    @Test
    public void testRecordDrivePermissionDeniedReason() {
        var watcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecords(
                                "Omnibox.MobileFusebox.Drive.PermissionDeniedReason",
                                DrivePermissionDeniedReason.ACCOUNT_RESTRICTED,
                                DrivePermissionDeniedReason.PAGE_NOT_SHOWN,
                                DrivePermissionDeniedReason.PAGE_FAILED_AFTER_SHOWN,
                                DrivePermissionDeniedReason.USER_CLOSED_AFTER_SHOWN)
                        .build();

        FuseboxMetrics.recordDrivePermissionDeniedReason(
                DrivePermissionDeniedReason.ACCOUNT_RESTRICTED);
        FuseboxMetrics.recordDrivePermissionDeniedReason(
                DrivePermissionDeniedReason.PAGE_NOT_SHOWN);
        FuseboxMetrics.recordDrivePermissionDeniedReason(
                DrivePermissionDeniedReason.PAGE_FAILED_AFTER_SHOWN);
        FuseboxMetrics.recordDrivePermissionDeniedReason(
                DrivePermissionDeniedReason.USER_CLOSED_AFTER_SHOWN);
        watcher.assertExpected();
    }

    @Test
    public void testRecordTabPickerOutcome() {
        var watcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                FuseboxMetrics.PICKER_OUTCOME_HISTOGRAM,
                                MobileFuseboxPickerOutcome.ATTACHMENT_ADDED)
                        .expectIntRecord(
                                HISTOGRAM_PICKER_OUTCOME_TABS,
                                MobileFuseboxPickerOutcome.ATTACHMENT_ADDED)
                        .build();

        FuseboxMetrics.recordTabPickerOutcome(MobileFuseboxPickerOutcome.ATTACHMENT_ADDED);
        watcher.assertExpected();
    }

    @Test
    public void testNotifyOmniboxSessionEnded_Navigated_RecordsAttachmentTypes() {
        mMetrics.notifyOmniboxSessionStarted();
        List<FuseboxAttachment> attachments =
                List.of(
                        createAttachment(FuseboxAttachmentButtonType.FILES),
                        createAttachment(FuseboxAttachmentButtonType.DRIVE_FILES));
        doReturn(attachments.iterator()).when(mModelList).iterator();

        var watcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecords(
                                "Omnibox.MobileFusebox.AttachmentTypeAtSubmission",
                                FuseboxAttachmentButtonType.FILES,
                                FuseboxAttachmentButtonType.DRIVE_FILES)
                        .expectIntRecords(
                                "Omnibox.MobileFusebox.AttachmentTypeAtSubmission.NTP",
                                FuseboxAttachmentButtonType.FILES,
                                FuseboxAttachmentButtonType.DRIVE_FILES)
                        .build();

        mMetrics.notifyOmniboxSessionEnded(
                true,
                PageClassification.INSTANT_NTP_WITH_OMNIBOX_AS_STARTING_FOCUS,
                AutocompleteRequestType.SEARCH,
                ModelMode.MODEL_MODE_GEMINI_REGULAR,
                mModelList);
        watcher.assertExpected();
    }

    @Test
    public void testNotifyOmniboxSessionEnded_Navigated_RecordsTabAttachmentCount() {
        mMetrics.notifyOmniboxSessionStarted();
        doReturn(Set.of(1, 2)).when(mModelList).getAttachedTabIds();
        doReturn(Collections.emptyIterator()).when(mModelList).iterator();
        var watcher = createTabAttachmentCountWatcher(2);

        mMetrics.notifyOmniboxSessionEnded(
                /* userDidNavigate= */ true,
                PageClassification.INSTANT_NTP_WITH_OMNIBOX_AS_STARTING_FOCUS,
                AutocompleteRequestType.AI_MODE,
                ModelMode.MODEL_MODE_GEMINI_REGULAR,
                mModelList);

        watcher.assertExpected();
    }

    @Test
    public void testNotifyOmniboxSessionEnded_Navigated_RecordsZeroTabAttachmentCount() {
        mMetrics.notifyOmniboxSessionStarted();
        doReturn(Set.of()).when(mModelList).getAttachedTabIds();
        doReturn(Collections.emptyIterator()).when(mModelList).iterator();
        var watcher = createTabAttachmentCountWatcher(0);

        mMetrics.notifyOmniboxSessionEnded(
                /* userDidNavigate= */ true,
                PageClassification.INSTANT_NTP_WITH_OMNIBOX_AS_STARTING_FOCUS,
                AutocompleteRequestType.AI_MODE,
                ModelMode.MODEL_MODE_GEMINI_REGULAR,
                mModelList);

        watcher.assertExpected();
    }

    @Test
    public void testNotifyOmniboxSessionEnded_Abandoned_DoesNotRecordTabAttachmentCount() {
        mMetrics.notifyOmniboxSessionStarted();
        var watcher = createTabAttachmentCountWatcher(null);

        mMetrics.notifyOmniboxSessionEnded(
                /* userDidNavigate= */ false,
                PageClassification.INSTANT_NTP_WITH_OMNIBOX_AS_STARTING_FOCUS,
                AutocompleteRequestType.AI_MODE,
                ModelMode.MODEL_MODE_GEMINI_REGULAR,
                mModelList);

        watcher.assertExpected();
    }

    @Test
    public void testRecordChipRemovedByUser() {
        var watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        FuseboxMetrics.CHIP_REMOVED_BY_USER_HISTOGRAM,
                        MobileFuseboxChipType.ATTACHMENT);
        FuseboxMetrics.recordChipRemovedByUser(MobileFuseboxChipType.ATTACHMENT);
        watcher.assertExpected();

        watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        FuseboxMetrics.CHIP_REMOVED_BY_USER_HISTOGRAM, MobileFuseboxChipType.TOOL);
        FuseboxMetrics.recordChipRemovedByUser(MobileFuseboxChipType.TOOL);
        watcher.assertExpected();
    }

    @Test
    public void testNotifyOmniboxSessionEnded_PlusButtonIphShownClicked_RecordsTrue() {
        mMetrics.notifyOmniboxSessionStarted();
        mMetrics.notifyPlusButtonIphShown();
        mMetrics.notifyAttachmentsPopupToggled(/* toShowPopup= */ true, mPropertyModel, mTracker);
        var watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        HISTOGRAM_POPUP_BUTTON_CLICKED_AFTER_IPH, true);

        endOmniboxSession();

        watcher.assertExpected();

        // Subsequent session without IPH shown should not emit again.
        mMetrics.notifyOmniboxSessionStarted();
        var secondSessionWatcher =
                HistogramWatcher.newBuilder()
                        .expectNoRecords(HISTOGRAM_POPUP_BUTTON_CLICKED_AFTER_IPH)
                        .build();
        endOmniboxSession();
        secondSessionWatcher.assertExpected();
    }

    @Test
    public void testNotifyOmniboxSessionEnded_PlusButtonIphShownNotClicked_RecordsFalse() {
        mMetrics.notifyOmniboxSessionStarted();
        mMetrics.notifyPlusButtonIphShown();
        var watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        HISTOGRAM_POPUP_BUTTON_CLICKED_AFTER_IPH, false);

        endOmniboxSession();

        watcher.assertExpected();
    }

    @Test
    public void testNotifyOmniboxSessionEnded_PlusButtonIphNotShown_RecordsNothing() {
        mMetrics.notifyOmniboxSessionStarted();
        mMetrics.notifyAttachmentsPopupToggled(/* toShowPopup= */ true, mPropertyModel, mTracker);
        var watcher =
                HistogramWatcher.newBuilder()
                        .expectNoRecords(HISTOGRAM_POPUP_BUTTON_CLICKED_AFTER_IPH)
                        .build();

        endOmniboxSession();

        watcher.assertExpected();
    }

    private static HistogramWatcher createTabAttachmentCountWatcher(
            @Nullable Integer expectedCount) {
        if (expectedCount == null) {
            return HistogramWatcher.newBuilder()
                    .expectNoRecords(FuseboxMetrics.TAB_ATTACHMENT_COUNT_AT_SUBMISSION_HISTOGRAM)
                    .build();
        }
        return HistogramWatcher.newSingleRecordWatcher(
                FuseboxMetrics.TAB_ATTACHMENT_COUNT_AT_SUBMISSION_HISTOGRAM, expectedCount);
    }

    private void endOmniboxSession() {
        mMetrics.notifyOmniboxSessionEnded(
                /* userDidNavigate= */ false,
                PageClassification.INSTANT_NTP_WITH_OMNIBOX_AS_STARTING_FOCUS,
                AutocompleteRequestType.SEARCH,
                ModelMode.MODEL_MODE_GEMINI_REGULAR,
                /* modelList= */ null);
    }

    private static FuseboxAttachment createAttachment(@FuseboxAttachmentButtonType int buttonType) {
        return FuseboxAttachment.forFile("title", "text/plain", new byte[0], 0L, buttonType);
    }
}
