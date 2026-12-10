// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.handoff;

import android.content.Intent;
import android.os.Build;
import android.os.Parcelable;
import android.provider.Browser;
import android.text.TextUtils;

import org.chromium.base.IntentUtils;
import org.chromium.base.metrics.RecordHistogram;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.IntentHandler;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.intents.BrowserIntentUtils.TabOpenType;
import org.chromium.chrome.browser.share.send_tab_to_self.PageContextBridge;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.components.embedder_support.util.UrlUtilities;
import org.chromium.content_public.browser.LoadUrlParams;

/**
 * Retention delegate that extracts unsubmitted form field values on the sending device and
 * populates them into the newly opened tab on the receiving device.
 */
@NullMarked
class HandoffFormDelegate implements HandoffRetentionDelegate {
    @Override
    public void populateHandoffData(Tab tab, HandoffStateBuilder builder) {
        if (!ChromeFeatureList.sCrossDeviceTaskHandoffPropagateFormFields.isEnabled()) {
            return;
        }
        byte[] pageContext = HandoffBridge.extractPageContext(tab.getWebContents());
        if (pageContext != null
                && pageContext.length > IntentHandler.MAX_HANDOFF_PAGE_CONTEXT_BYTES) {
            pageContext = null;
        }
        builder.setPageContext(pageContext);
    }

    /**
     * For a Handoff launch that opens a new regular tab and passes the SDK, policy, URL, and
     * feature checks, records whether it carried trusted PageContext and, if so, fills {@code
     * resultTab} via {@link PageContextBridge#fillWebContents}. Always scrubs {@link
     * IntentHandler#EXTRA_HANDOFF_TRUST_TOKEN} and {@link IntentHandler#EXTRA_HANDOFF_PAGE_CONTEXT}
     * from {@code intent}.
     *
     * @param resultTab The newly opened tab to populate, or null if no tab was created.
     * @param intent The incoming launch intent carrying any Handoff extras.
     * @param loadUrlParams The navigation parameters for the URL being loaded into the tab.
     */
    static void maybeFillHandoffFormFields(
            @Nullable Tab resultTab, Intent intent, LoadUrlParams loadUrlParams) {
        try {
            // 1. Verify the Handoff intent, tab, SDK level, new-tab extra, and policy.
            if (resultTab == null
                    || resultTab.isOffTheRecord()
                    || !IntentHandler.isIntentFromHandoff(intent)
                    || Build.VERSION.SDK_INT < HandoffUtils.HANDOFF_SDK_VERSION
                    || !IntentUtils.safeGetBooleanExtra(intent, Browser.EXTRA_CREATE_NEW_TAB, false)
                    || IntentHandler.getTabOpenType(intent) != TabOpenType.OPEN_NEW_TAB
                    || HandoffUtils.isDisallowedByPolicy(resultTab.getContext())) {
                return;
            }

            // 2. Verify the loaded URL matches EXTRA_HANDOFF_URL before querying feature flags so
            // unrelated navigations do not prematurely activate Finch trials.
            String handoffUrl =
                    IntentUtils.safeGetStringExtra(intent, IntentHandler.EXTRA_HANDOFF_URL);
            if (handoffUrl == null
                    || !TextUtils.equals(loadUrlParams.getUrl(), handoffUrl.trim())
                    || !UrlUtilities.isHttpOrHttps(loadUrlParams.getUrl())
                    || !ChromeFeatureList.isEnabled(ChromeFeatureList.CROSS_DEVICE_TASK_HANDOFF)
                    || !ChromeFeatureList.sCrossDeviceTaskHandoffPropagateFormFields.isEnabled()) {
                return;
            }

            // 3. LaunchIntentDispatcher only attaches a self-trusted token to form payloads that
            // arrive through permission-gated HandoffIntentDispatcher, so URL and scroll Handoffs
            // (and forged launches) record false here.
            Parcelable rawTrustToken =
                    IntentUtils.safeGetParcelableExtra(
                            intent, IntentHandler.EXTRA_HANDOFF_TRUST_TOKEN);
            boolean hasTrustedFormToken =
                    rawTrustToken instanceof Intent trustToken
                            && IntentUtils.isTrustedIntentFromSelf(trustToken);
            byte[] pageContext =
                    hasTrustedFormToken ? IntentHandler.getHandoffPageContext(intent) : null;
            RecordHistogram.recordBooleanHistogram(
                    "Android.Handoff.FormPropagation.ReceivedWithPageContext", pageContext != null);
            if (pageContext == null) {
                return;
            }

            // 4. PageContext binds to the document URL, so drop the fragment before filling.
            PageContextBridge.fillWebContents(
                    resultTab, pageContext, loadUrlParams.getUrl().split("#", 2)[0]);
        } finally {
            // Always scrub so the token and form data cannot replay across tab restoration or
            // subsequent navigations.
            IntentUtils.safeRemoveExtra(intent, IntentHandler.EXTRA_HANDOFF_TRUST_TOKEN);
            IntentUtils.safeRemoveExtra(intent, IntentHandler.EXTRA_HANDOFF_PAGE_CONTEXT);
        }
    }
}
