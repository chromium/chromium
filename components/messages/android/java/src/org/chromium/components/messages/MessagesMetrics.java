// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.components.messages;

import org.chromium.base.TimeUtils;
import org.chromium.base.metrics.RecordHistogram;
import org.chromium.build.annotations.NullMarked;

/**
 * Static utility methods for recording messages related metrics. TODO(crbug.com/40877562): remove
 * logs.
 */
@NullMarked
public class MessagesMetrics {
    private static final String ENQUEUED_HISTOGRAM_NAME = "Android.Messages.Enqueued";
    private static final String ENQUEUED_HIDDEN_HISTOGRAM_NAME = "Android.Messages.Enqueued.Hidden";
    private static final String ENQUEUED_VISIBLE_HISTOGRAM_NAME =
            "Android.Messages.Enqueued.Visible";
    private static final String FULLY_VISIBLE_NAME = "Android.Messages.FullyVisible";
    private static final String DISMISSED_WITHOUT_FULLY_VISIBLE =
            "Android.Messages.DismissedWithoutFullyVisible";
    private static final String DISMISSED_HISTOGRAM_PREFIX = "Android.Messages.Dismissed.";
    private static final String TIME_TO_ACTION_HISTOGRAM_PREFIX = "Android.Messages.TimeToAction.";
    static final String STACKING_TIME_TO_FULLY_SHOW_PREFIX = "Android.Messages.TimeToFullyShow.";

    /** Records metrics when a message is being enqueued. */
    static void recordMessageEnqueued(@MessageIdentifier int messageIdentifier) {
        RecordHistogram.recordEnumeratedHistogram(
                ENQUEUED_HISTOGRAM_NAME, messageIdentifier, MessageIdentifier.COUNT);
    }

    /** Records metrics when a message is hidden after being enqueued. */
    static void recordMessageEnqueuedHidden(@MessageIdentifier int enqueuedMessage) {
        RecordHistogram.recordEnumeratedHistogram(
                ENQUEUED_HIDDEN_HISTOGRAM_NAME, enqueuedMessage, MessageIdentifier.COUNT);
    }

    /** Records metrics when a message is visible after being enqueued. */
    static void recordMessageEnqueuedVisible(@MessageIdentifier int messageIdentifier) {
        RecordHistogram.recordEnumeratedHistogram(
                ENQUEUED_VISIBLE_HISTOGRAM_NAME, messageIdentifier, MessageIdentifier.COUNT);
    }

    /** Records metrics when a message is dismissed. */
    static void recordDismissReason(
            @MessageIdentifier int messageIdentifier, @DismissReason int dismissReason) {
        String histogramName =
                DISMISSED_HISTOGRAM_PREFIX + messageIdentifierToHistogramSuffix(messageIdentifier);
        RecordHistogram.recordEnumeratedHistogram(
                histogramName, dismissReason, DismissReason.MAX_VALUE + 1);
    }

    /**
     * Records metrics with duration of time a message was visible before it was dismissed by a user
     * action.
     */
    static void recordTimeToAction(@MessageIdentifier int messageIdentifier, long durationMs) {
        String histogramSuffix = messageIdentifierToHistogramSuffix(messageIdentifier);
        RecordHistogram.deprecatedRecordMediumTimesHistogram(
                TIME_TO_ACTION_HISTOGRAM_PREFIX + histogramSuffix, durationMs);
    }

    /**
     * Record the id of candidate which will be fully visible.
     *
     * @param messageIdentifier The id of the next front message.
     * @param durationMs The time (in ms) taken to fully show the message.
     */
    static void recordTimeToFullyShow(@MessageIdentifier int messageIdentifier, long durationMs) {
        String histogramSuffix = messageIdentifierToHistogramSuffix(messageIdentifier);
        RecordHistogram.deprecatedRecordMediumTimesHistogram(
                STACKING_TIME_TO_FULLY_SHOW_PREFIX + histogramSuffix, durationMs);
    }

    /** Record the message has been fully visible. */
    static void recordFullyVisible(@MessageIdentifier int messageIdentifier) {
        RecordHistogram.recordEnumeratedHistogram(
                FULLY_VISIBLE_NAME, messageIdentifier, MessageIdentifier.COUNT);
    }

    /** Record when the message is dismissed without being fully visible before. */
    static void recordDismissedWithoutFullyVisible(@MessageIdentifier int messageIdentifier) {
        RecordHistogram.recordEnumeratedHistogram(
                DISMISSED_WITHOUT_FULLY_VISIBLE, messageIdentifier, MessageIdentifier.COUNT);
    }

    /**
     * Returns current timestamp in milliseconds to be used when recording message's visible
     * duration.
     */
    static long now() {
        return TimeUtils.uptimeMillis();
    }

    /**
     * Returns a histogram suffix string that corresponds to message identifier of the current
     * message. Update this function when adding a new message identifier.
     */
    // LINT.IfChange(MessageIdentifierToHistogramSuffix)
    public static String messageIdentifierToHistogramSuffix(
            @MessageIdentifier int messageIdentifier) {
        switch (messageIdentifier) {
            case MessageIdentifier.TEST_MESSAGE:
                return "TestMessage";
            case MessageIdentifier.SAVE_PASSWORD:
                return "SavePassword";
            case MessageIdentifier.UPDATE_PASSWORD:
                return "UpdatePassword";
            case MessageIdentifier.GENERATED_PASSWORD_SAVED:
                return "GeneratedPasswordSaved";
            case MessageIdentifier.POPUP_BLOCKED:
                return "PopupBlocked";
            case MessageIdentifier.SAFETY_TIP:
                return "SafetyTip";
            case MessageIdentifier.SAVE_ADDRESS_PROFILE:
                return "SaveAddressProfile";
            case MessageIdentifier.MERCHANT_TRUST:
                return "MerchantTrust";
            case MessageIdentifier.READER_MODE:
                return "ReaderMode";
            case MessageIdentifier.SAVE_CARD:
                return "SaveCard";
            case MessageIdentifier.CHROME_SURVEY:
                return "ChromeSurvey";
            case MessageIdentifier.NOTIFICATION_BLOCKED:
                return "NotificationBlocked";
            case MessageIdentifier.PERMISSION_UPDATE:
                return "PermissionUpdate";
            case MessageIdentifier.ADS_BLOCKED:
                return "AdsBlocked";
            case MessageIdentifier.DOWNLOAD_PROGRESS:
                return "DownloadProgress";
            case MessageIdentifier.SYNC_ERROR:
                return "SyncError";
            case MessageIdentifier.SHARED_HIGHLIGHTING:
                return "SharedHighlighting";
            case MessageIdentifier.NEAR_OOM_REDUCTION:
                return "NearOomReduction";
            case MessageIdentifier.INSTALLABLE_AMBIENT_BADGE:
                return "InstallableAmbientBadge";
            case MessageIdentifier.AUTO_DARK_WEB_CONTENTS:
                return "AutoDarkWebContents";
            case MessageIdentifier.TAILORED_SECURITY_ENABLED:
                return "TailoredSecurityEnabled";
            case MessageIdentifier.TAILORED_SECURITY_DISABLED:
                return "TailoredSecurityDisabled";
            case MessageIdentifier.VR_SERVICES_UPGRADE:
                return "VrServicesUpgrade";
            case MessageIdentifier.AR_CORE_UPGRADE:
                return "ArCoreUpgrade";
            case MessageIdentifier.ABOUT_THIS_SITE:
                return "AboutThisSite";
            case MessageIdentifier.TRANSLATE:
                return "Translate";
            case MessageIdentifier.OFFER_NOTIFICATION:
                return "OfferNotification";
            case MessageIdentifier.EXTERNAL_NAVIGATION:
                return "ExternalNavigation";
            case MessageIdentifier.FRAMEBUST_BLOCKED:
                return "FramebustBlocked";
            case MessageIdentifier.INVALID_MESSAGE:
                return "InvalidMessage";
            case MessageIdentifier.DESKTOP_SITE_GLOBAL_DEFAULT_OPT_OUT:
                return "DesktopSiteGlobalDefaultOptOut";
            case MessageIdentifier.DESKTOP_SITE_GLOBAL_OPT_IN:
                return "DesktopSiteGlobalOptIn";
            case MessageIdentifier.DOWNLOAD_INCOGNITO_WARNING:
                return "DownloadIncognitoWarning";
            case MessageIdentifier.CVC_SAVE:
                return "CvcSave";
            case MessageIdentifier.DESKTOP_SITE_WINDOW_SETTING:
                return "DesktopSiteWindowSetting";
            case MessageIdentifier.PROMPT_HATS_LOCATION_CUSTOM_INVITATION:
                return "PromptHatsLocationCustomInvitation";
            case MessageIdentifier.PROMPT_HATS_LOCATION_GENERIC_INVITATION:
                return "PromptHatsLocationGenericInvitation";
            case MessageIdentifier.PROMPT_HATS_CAMERA_CUSTOM_INVITATION:
                return "PromptHatsCameraCustomInvitation";
            case MessageIdentifier.PROMPT_HATS_CAMERA_GENERIC_INVITATION:
                return "PromptHatsCameraGenericInvitation";
            case MessageIdentifier.PROMPT_HATS_MICROPHONE_CUSTOM_INVITATION:
                return "PromptHatsMicrophoneCustomInvitation";
            case MessageIdentifier.PROMPT_HATS_MICROPHONE_GENERIC_INVITATION:
                return "PromptHatsMicrophoneGenericInvitation";
            case MessageIdentifier.PERMISSION_BLOCKED:
                return "PermissionBlocked";
            case MessageIdentifier.SAVE_CARD_FAILURE:
                return "SaveCardFailure";
            case MessageIdentifier.VIRTUAL_CARD_ENROLL_FAILURE:
                return "VirtualCardEnrollFailure";
            case MessageIdentifier.DEFAULT_BROWSER_PROMO:
                return "DefaultBrowserPromo";
            case MessageIdentifier.TAB_REMOVED_THROUGH_COLLABORATION:
                return "TabRemovedThroughCollaboration";
            case MessageIdentifier.TAB_NAVIGATED_THROUGH_COLLABORATION:
                return "TabNavigatedThroughCollaboration";
            case MessageIdentifier.COLLABORATION_MEMBER_ADDED:
                return "CollaborationMemberAdded";
            case MessageIdentifier.COLLABORATION_REMOVED:
                return "CollaborationRemoved";
            case MessageIdentifier.CCT_ACCOUNT_MISMATCH_NOTICE:
                return "CctAccountMismatchNotice";
            case MessageIdentifier.OS_ADVANCED_PROTECTION_SETTING_CHANGED_MESSAGE:
                return "OsAdvancedProtectionSettingChangedMessage";
            case MessageIdentifier.UPDATE_CHROME_FOR_TAB_GROUP_SHARE:
                return "UpdateChromeForTabGroupShare";
            case MessageIdentifier.RELOAD_PAGE:
                return "ReloadPage";
            case MessageIdentifier.MULTI_INSTANCE_CREATION_LIMIT:
                return "MultiInstanceCreationLimit";
            case MessageIdentifier.PERMISSION_PROMPT_LOUD:
                return "PermissionPromptLoud";
            case MessageIdentifier.SAVE_UPDATE_ENTITY:
                return "SaveUpdateEntity";
            case MessageIdentifier.SIGNIN_SURVEY:
                return "SigninSurvey";
            case MessageIdentifier.EXTENSIONS_REQUEST_ACCESS:
                return "ExtensionsRequestAccess";
            case MessageIdentifier.KNOWN_INTERCEPTION_DISCLOSURE:
                return "KnownInterceptionDisclosure";
            case MessageIdentifier.GLIC_WINDOW_RESIZED:
                return "GlicWindowResized";
            case MessageIdentifier.EXTENSION_DEV_TOOLS:
                return "ExtensionDevTools";
            case MessageIdentifier.PERSONAL_CONTEXT_FETCHING_FAILURE:
                return "PersonalContextFetchingFailure";
            case MessageIdentifier.PRIVATE_INFERENCE_NOTICE:
                return "PrivateInferenceNotice";
            case MessageIdentifier.CONTEXTUAL_TASKS_WINDOW_RESIZED:
                return "ContextualTasksWindowResized";
            case MessageIdentifier.IMMERSIVE_PLAYBACK_CONFIRMATION:
                return "ImmersivePlaybackConfirmation";
            case MessageIdentifier.INTRANET_REDIRECT:
                return "IntranetRedirect";
            case MessageIdentifier.PASSWORD_SAVED_CONFIRMATION:
                return "PasswordSavedConfirmation";
            case MessageIdentifier.EMAIL_VERIFIED:
                return "EmailVerified";
            case MessageIdentifier.RESURRECT_CHURNED_USERS:
                return "ResurrectChurnedUsers";
            case MessageIdentifier.EMAIL_VERIFICATION_ERROR:
                return "EmailVerificationError";
            case MessageIdentifier.EMAIL_VERIFICATION_LOADING:
                return "EmailVerificationLoading";
            case MessageIdentifier.IN_APP_UPDATE:
                return "InAppUpdate";
            case MessageIdentifier.ACTOR_NOTIFICATION_OPT_IN:
                return "ActorNotificationOptIn";
            default:
                return "Unknown";
        }
    }

    // LINT.ThenChange(//components/messages/android/message_enums.h:MessageIdentifier)

    static String getEnqueuedHistogramNameForTesting() {
        return ENQUEUED_HISTOGRAM_NAME;
    }

    static String getDismissHistogramNameForTesting(@MessageIdentifier int messageIdentifier) {
        return DISMISSED_HISTOGRAM_PREFIX + messageIdentifierToHistogramSuffix(messageIdentifier);
    }
}
