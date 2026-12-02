// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.handoff;

import static org.chromium.chrome.browser.handoff.HandoffController.HANDOFF_SDK_VERSION;

import android.content.Intent;
import android.os.Build;
import android.os.Parcelable;
import android.provider.Browser;
import android.text.TextUtils;

import org.chromium.base.IntentUtils;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.IntentHandler;
import org.chromium.chrome.browser.IntentHandler.TabOpenType;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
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
     * Extracts and unconditionally scrubs {@link IntentHandler#EXTRA_HANDOFF_TRUST_TOKEN} and
     * {@link IntentHandler#EXTRA_HANDOFF_PAGE_CONTEXT} from {@code intent}, then populates {@code
     * resultTab} via {@link PageContextBridge#fillWebContents} if the trust token is self-trusted
     * and all preconditions hold (non-null regular tab, SDK >= {@link
     * HandoffController#HANDOFF_SDK_VERSION}, {@link Browser#EXTRA_CREATE_NEW_TAB} with {@link
     * TabOpenType#OPEN_NEW_TAB}, allowed by policy, HTTP/HTTPS URL matching {@link
     * IntentHandler#EXTRA_HANDOFF_URL}, and feature flags enabled). Binds to the fragment-free URL.
     *
     * @param resultTab The newly opened tab to populate, or null if no tab was created.
     * @param intent The incoming launch intent carrying any Handoff extras.
     * @param loadUrlParams The navigation parameters for the URL being loaded into the tab.
     */
    static void maybeFillHandoffFormFields(
            @Nullable Tab resultTab, Intent intent, LoadUrlParams loadUrlParams) {
        // 1. Extract and immediately scrub the trust token and PageContext extras so they cannot
        // replay across tab restoration or subsequent navigations.
        Parcelable rawTrustToken =
                IntentUtils.safeGetParcelableExtra(intent, IntentHandler.EXTRA_HANDOFF_TRUST_TOKEN);
        IntentUtils.safeRemoveExtra(intent, IntentHandler.EXTRA_HANDOFF_TRUST_TOKEN);
        boolean isTrustedHandoff =
                rawTrustToken instanceof Intent trustToken
                        && IntentUtils.isTrustedIntentFromSelf(trustToken);
        byte[] pageContext = isTrustedHandoff ? IntentHandler.getHandoffPageContext(intent) : null;
        IntentUtils.safeRemoveExtra(intent, IntentHandler.EXTRA_HANDOFF_PAGE_CONTEXT);

        // 2. Verify the trusted PageContext, tab, SDK level, new-tab extra, and policy.
        if (pageContext == null
                || resultTab == null
                || resultTab.isOffTheRecord()
                || Build.VERSION.SDK_INT < HANDOFF_SDK_VERSION
                || !IntentUtils.safeGetBooleanExtra(intent, Browser.EXTRA_CREATE_NEW_TAB, false)
                || IntentHandler.getTabOpenType(intent) != TabOpenType.OPEN_NEW_TAB
                || HandoffController.isDisallowedByPolicy(resultTab.getContext())) {
            return;
        }

        // 3. Verify the loaded URL matches EXTRA_HANDOFF_URL before querying feature flags so
        // unrelated navigations do not prematurely activate Finch trials.
        String handoffUrl = IntentUtils.safeGetStringExtra(intent, IntentHandler.EXTRA_HANDOFF_URL);
        if (handoffUrl == null
                || !TextUtils.equals(loadUrlParams.getUrl(), handoffUrl.trim())
                || !UrlUtilities.isHttpOrHttps(loadUrlParams.getUrl())
                || !ChromeFeatureList.isEnabled(ChromeFeatureList.CROSS_DEVICE_TASK_HANDOFF)
                || !ChromeFeatureList.sCrossDeviceTaskHandoffPropagateFormFields.isEnabled()) {
            return;
        }

        // 4. PageContext binds to the document URL, so drop the fragment before filling.
        PageContextBridge.fillWebContents(
                resultTab, pageContext, loadUrlParams.getUrl().split("#", 2)[0]);
    }
}
