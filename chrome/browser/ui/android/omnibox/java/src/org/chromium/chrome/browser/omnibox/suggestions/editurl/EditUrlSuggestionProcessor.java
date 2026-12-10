// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.omnibox.suggestions.editurl;

import static org.chromium.build.NullUtil.assumeNonNull;

import android.text.TextUtils;

import org.chromium.base.metrics.RecordUserAction;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.history_clusters.HistoryClustersTabHelper;
import org.chromium.chrome.browser.omnibox.R;
import org.chromium.chrome.browser.omnibox.styles.OmniboxDrawableState;
import org.chromium.chrome.browser.omnibox.styles.OmniboxResourceProvider;
import org.chromium.chrome.browser.omnibox.styles.SuggestionSpannable;
import org.chromium.chrome.browser.omnibox.suggestions.AutocompleteUIContext;
import org.chromium.chrome.browser.omnibox.suggestions.base.BaseSuggestionViewProcessor;
import org.chromium.chrome.browser.omnibox.suggestions.base.BaseSuggestionViewProperties.Action;
import org.chromium.chrome.browser.omnibox.suggestions.basic.SuggestionViewProperties;
import org.chromium.chrome.browser.share.ShareDelegate;
import org.chromium.chrome.browser.share.ShareDelegate.ShareOrigin;
import org.chromium.chrome.browser.tab.SadTab;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.components.embedder_support.util.UrlUtilities;
import org.chromium.components.omnibox.AutocompleteInput;
import org.chromium.components.omnibox.AutocompleteMatch;
import org.chromium.components.omnibox.OmniboxCapabilities;
import org.chromium.components.omnibox.suggestions.OmniboxSuggestionUiType;
import org.chromium.components.ukm.UkmRecorder;
import org.chromium.components.web_distiller.core.WebDistillerUrlUtils;
import org.chromium.ui.base.Clipboard;
import org.chromium.ui.modelutil.PropertyModel;
import org.chromium.url.GURL;

import java.util.Arrays;
import java.util.function.Supplier;

/**
 * This class controls the interaction of the "edit url" suggestion item with the rest of the
 * suggestions list. This class also serves as a mediator, containing logic that interacts with the
 * rest of Chrome.
 */
@NullMarked
public class EditUrlSuggestionProcessor extends BaseSuggestionViewProcessor {
    private final @Nullable Supplier<ShareDelegate> mShareDelegateSupplier;
    private final Supplier<@Nullable Tab> mTabSupplier;

    /**
     * @param uiContext Context object containing common UI dependencies.
     */
    public EditUrlSuggestionProcessor(AutocompleteUIContext uiContext) {
        super(uiContext);
        mTabSupplier = uiContext.activityTabSupplier;
        mShareDelegateSupplier = uiContext.shareDelegateSupplier;
    }

    @Override
    public boolean doesProcessSuggestion(AutocompleteMatch suggestion, int position) {
        // The what-you-typed suggestion can potentially appear as the second suggestion in some
        // cases. If the first suggestion isn't the one we want, ignore all subsequent suggestions.
        if (position != 0) return false;

        // Fall back to the base suggestion processor when retaining omnibox on focus so as not to
        // show mobile-optimized actions in a desktop-like context.
        if (OmniboxCapabilities.hasDesktopExperience(mContext)) return false;

        if (!UrlUtilities.isAcceptedScheme(suggestion.getUrl())) return false;

        Tab activeTab = mTabSupplier.get();
        if (activeTab == null || !activeTab.isInitialized() || SadTab.isShowing(activeTab)) {
            return false;
        }

        if (!suggestion.isWhatYouTyped() || !suggestion.getUrl().equals(activeTab.getUrl())) {
            return false;
        }

        return true;
    }

    @Override
    public int getViewTypeId() {
        return OmniboxSuggestionUiType.EDIT_URL_SUGGESTION;
    }

    @Override
    public PropertyModel createModel() {
        return createPropertyModel(SuggestionViewProperties.ALL_KEYS);
    }

    @Override
    public void populateModel(
            AutocompleteInput input,
            AutocompleteMatch suggestion,
            PropertyModel model,
            int position) {
        super.populateModel(input, suggestion, model, position);

        var tab = mTabSupplier.get();
        assumeNonNull(tab);
        var title = suggestion.getDescription();
        if (!tab.isLoading()) {
            title = tab.getTitle();
        } else if (TextUtils.isEmpty(title)) {
            title = mUiContext.resourceProvider.getString(R.string.tab_loading_default_title);
        }

        boolean isSearch = suggestion.isSearchSuggestion();
        OmniboxResourceProvider resourceProvider = mUiContext.resourceProvider;
        SuggestionSpannable textLine1 = new SuggestionSpannable(title);
        applyTextColor(textLine1, resourceProvider.getSuggestionPrimaryTextColor());
        model.set(
                SuggestionViewProperties.TEXT_LINE_2_CONTENT_DISPLAY_TYPE,
                isSearch
                        ? SuggestionViewProperties.TextLine2ContentDisplayType.DESCRIPTION
                        : SuggestionViewProperties.TextLine2ContentDisplayType.URL);
        model.set(SuggestionViewProperties.TEXT_LINE_1_TEXT, textLine1);

        SuggestionSpannable textLine2 = null;
        if (!isSearch) {
            textLine2 = new SuggestionSpannable(suggestion.getDisplayText());
            applyTextColor(textLine2, resourceProvider.getSuggestionUrlTextColor());
        }
        model.set(SuggestionViewProperties.TEXT_LINE_2_TEXT, textLine2);
        model.set(
                SuggestionViewProperties.TEXT_LINE_2_URL_DOMAIN_END_INDEX,
                !isSearch ? getSuggestionUrlDomainEndIndex(suggestion, textLine2) : 0);

        String pageTitle = isSearch ? suggestion.getDisplayText() : suggestion.getDescription();
        String pageDomain = suggestion.getUrl().getHost();
        if (pageDomain.startsWith("www.")) {
            pageDomain = pageDomain.substring(4);
        }

        setActionButtons(
                model,
                Arrays.asList(
                        new Action(
                                OmniboxDrawableState.forSmallIcon(
                                        mUiContext.resourceProvider,
                                        R.drawable.ic_share_white_24dp,
                                        true),
                                mUiContext.resourceProvider.getString(
                                        isSearch
                                                ? R.string.accessibility_omnibox_btn_share_srp
                                                : R.string.accessibility_omnibox_btn_share_url,
                                        pageTitle,
                                        pageDomain),
                                null,
                                this::onShareLink),
                        new Action(
                                OmniboxDrawableState.forSmallIcon(
                                        mUiContext.resourceProvider,
                                        R.drawable.ic_content_copy,
                                        true),
                                mUiContext.resourceProvider.getString(
                                        isSearch
                                                ? R.string.accessibility_omnibox_btn_copy_srp
                                                : R.string.accessibility_omnibox_btn_copy_url,
                                        pageTitle,
                                        pageDomain),
                                () -> onCopyLink(suggestion)),
                        new Action(
                                OmniboxDrawableState.forSmallIcon(
                                        mUiContext.resourceProvider, R.drawable.ic_edit_24dp, true),
                                mUiContext.resourceProvider.getString(
                                        isSearch
                                                ? R.string.accessibility_omnibox_btn_edit_query
                                                : R.string.accessibility_omnibox_btn_edit_url,
                                        isSearch ? pageTitle : pageDomain),
                                () -> onEditLink(suggestion))));

        fetchSuggestionFavicon(model, suggestion.getUrl());
    }

    @Override
    protected void onSuggestionClicked(AutocompleteMatch suggestion, int position, int modifiers) {
        RecordUserAction.record("Omnibox.EditUrlSuggestion.Tap");
        super.onSuggestionClicked(suggestion, position, modifiers);
    }

    /** Invoked when user interacts with Share action button. */
    private void onShareLink() {
        RecordUserAction.record("Omnibox.EditUrlSuggestion.Share");
        Tab tab = mTabSupplier.get();
        if (tab == null) return;
        var webContents = tab.getWebContents();
        if (webContents != null) {
            // TODO(ender): find out if this is still captured anywhere.
            new UkmRecorder(webContents, "Omnibox.EditUrlSuggestion.Share")
                    .addBooleanMetric("HasOccurred")
                    .record();
        }
        mSuggestionHost.finishInteraction();
        // TODO(mdjones): This should only share the displayed URL instead of the background tab.
        assumeNonNull(mShareDelegateSupplier);
        mShareDelegateSupplier.get().share(tab, false, ShareOrigin.EDIT_URL);
    }

    /** Invoked when user interacts with Copy action button. */
    private void onCopyLink(AutocompleteMatch suggestion) {
        RecordUserAction.record("Omnibox.EditUrlSuggestion.Copy");
        Tab tab = mTabSupplier.get();
        if (tab != null) HistoryClustersTabHelper.onCurrentTabUrlCopied(tab.getWebContents());
        GURL cleanUrl = WebDistillerUrlUtils.getOriginalUrlFromDistillerUrl(suggestion.getUrl());
        Clipboard.getInstance().copyUrlToClipboard(cleanUrl);
    }

    /** Invoked when user interacts with Edit action button. */
    private void onEditLink(AutocompleteMatch suggestion) {
        RecordUserAction.record("Omnibox.EditUrlSuggestion.Edit");
        mSuggestionHost.onRefineSuggestion(suggestion);
    }
}
