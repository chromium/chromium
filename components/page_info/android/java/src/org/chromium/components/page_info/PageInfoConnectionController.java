// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.components.page_info;

import android.text.SpannableStringBuilder;
import android.view.View;
import android.view.ViewGroup;
import android.widget.FrameLayout;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.content_public.browser.WebContents;
import org.chromium.ui.text.ChromeClickableSpan;
import org.chromium.ui.text.SpanApplier;
import org.chromium.ui.text.SpanApplier.SpanInfo;

/** Class for controlling the page info connection section. */
@NullMarked
public class PageInfoConnectionController
        implements PageInfoSubpageController, ConnectionInfoView.ConnectionInfoDelegate {
    private final PageInfoMainController mMainController;
    private final WebContents mWebContents;
    private final PageInfoRowView mRowView;
    private final PageInfoControllerDelegate mDelegate;
    private final @Nullable String mContentPublisher;
    private final boolean mIsInternalPage;
    private @Nullable String mTitle;
    private @Nullable ConnectionInfoView mInfoView;
    private @Nullable ViewGroup mContainer;

    public PageInfoConnectionController(
            PageInfoMainController mainController,
            PageInfoRowView view,
            WebContents webContents,
            PageInfoControllerDelegate delegate,
            @Nullable String publisher,
            boolean isInternalPage) {
        mMainController = mainController;
        mRowView = view;
        mWebContents = webContents;
        mDelegate = delegate;
        mContentPublisher = publisher;
        mIsInternalPage = isInternalPage;
    }

    private void launchSubpage() {
        mMainController.recordAction(PageInfoAction.PAGE_INFO_SECURITY_DETAILS_OPENED);
        mMainController.launchSubpage(this);
    }

    @Override
    public @Nullable String getSubpageTitle() {
        return mTitle;
    }

    @Override
    public View createViewForSubpage(ViewGroup parent) {
        mContainer = new FrameLayout(mRowView.getContext());
        mInfoView = ConnectionInfoView.create(mRowView.getContext(), mWebContents, this);
        return mContainer;
    }

    @Override
    public @Nullable View getCurrentSubpageView() {
        return mContainer;
    }

    @Override
    public void onSubpageRemoved() {
        mContainer = null;
        if (mInfoView != null) {
            mInfoView.onDismiss();
            mInfoView = null;
        }
    }

    /** Whether clicking the row opens the connection info subpage. */
    private boolean isConnectionDetailsLinkVisible() {
        // If Paint Preview is being shown, it completely obstructs the WebContents and users
        // cannot interact with it. Hence, showing connection details is not relevant.
        return mContentPublisher == null
                && !mDelegate.isShowingOfflinePage()
                && !mDelegate.isShowingPaintPreviewPage()
                && mDelegate.getPdfPageType() == 0
                && !mIsInternalPage;
    }

    /**
     * Sets the summary and detailed description strings for a suspicious site warning.
     *
     * @param summary Security summary message.
     * @param details Security details message.
     */
    // TODO(crbug.com/567416762): Rename to show this is only for suspicious sites
    public void setSecurityDescription(String summary, String details) {
        // Display the appropriate connection message.
        SpannableStringBuilder messageBuilder = new SpannableStringBuilder();
        CharSequence title = null;
        CharSequence subtitle = null;
        boolean hasClickCallback;

        assert mRowView.getContext() != null;
        if (mContentPublisher != null) {
            messageBuilder.append(
                    mRowView.getContext()
                            .getString(R.string.page_info_domain_hidden, mContentPublisher));
        } else if (mDelegate.isShowingPaintPreviewPage()) {
            messageBuilder.append(mDelegate.getPaintPreviewPageConnectionMessage());
        } else if (mDelegate.getOfflinePageConnectionMessage() != null) {
            messageBuilder.append(mDelegate.getOfflinePageConnectionMessage());
        } else if (mDelegate.getPdfPageType() != 0) {
            messageBuilder.append(mDelegate.getPdfPageConnectionMessage());
        } else {
            if (!summary.isEmpty()) {
                title = summary;
            }
            CharSequence textWithSpans = null;
            SpanInfo spanInfo =
                    new SpanInfo(
                            "<link>",
                            "</link>",
                            new ChromeClickableSpan(
                                    mRowView.getContext(),
                                    (view) -> mMainController.openSafeBrowsingHelpCenter()));
            try {
                textWithSpans = SpanApplier.applySpans(details, spanInfo);
            } catch (IllegalArgumentException e) {
                textWithSpans = null;
            }
            if (textWithSpans != null) {
                messageBuilder.append(textWithSpans);
            } else {
                messageBuilder.append(details.replace("<link>", "").replace("</link>", ""));
            }
        }

        // When a preview is being shown for a secure page, the security message is not shown. Thus,
        // messageBuilder maybe empty.
        if (messageBuilder.length() > 0) {
            subtitle = messageBuilder;
        }
        hasClickCallback = isConnectionDetailsLinkVisible();

        setConnectionInfo(title, subtitle, hasClickCallback);
    }

    // TODO(crbug.com/567416762): Rename to show this is only for suspicious sites, or inline into
    // its only caller.
    private void setConnectionInfo(
            @Nullable CharSequence title,
            @Nullable CharSequence subtitle,
            boolean hasClickCallback) {
        PageInfoRowView.ViewParams rowParams = new PageInfoRowView.ViewParams();
        mTitle = title != null ? title.toString() : null;
        rowParams.title = mTitle;
        rowParams.subtitle = subtitle;
        rowParams.visible = rowParams.title != null || rowParams.subtitle != null;
        rowParams.iconResId = R.drawable.page_info_shield_question;
        rowParams.iconTint = R.color.default_text_color_error;
        rowParams.titleTint = R.color.default_text_color_error;
        if (hasClickCallback) rowParams.clickCallback = this::launchSubpage;
        mRowView.setParams(rowParams);
        mMainController.updateConnectionWrapperVisibility();
    }

    @Override
    public void onReady(ConnectionInfoView infoView) {
        if (mContainer != null) {
            mContainer.addView(infoView.getView());
        }
    }

    @Override
    public void dismiss(int actionOnContent) {
        mMainController.exitSubpage();
    }

    @Override
    public void clearData() {}

    @Override
    public void updateRowIfNeeded() {}

    @Override
    public void updateSubpageIfNeeded() {}
}
