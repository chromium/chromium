// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.components.page_info;

import android.view.View;
import android.view.ViewGroup;

import org.jni_zero.CalledByNative;
import org.jni_zero.JniPtr;
import org.jni_zero.JniType;
import org.jni_zero.JniTypeToken;
import org.jni_zero.JniUniquePtr;
import org.jni_zero.NativeMethods;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.content_public.browser.WebContents;

/**
 * Controls the display of connection security information in the PageInfo UI. If the connection is
 * secure, a single row showing just the summary of the connection security description (i.e.
 * "Connection is secure") is displayed and it functions as a button to show a
 * ConnectionSecurityView as a PageInfo subpage. If the connection is not secure, the
 * ConnectionSecurityView is shown directly in the PageInfo UI.
 */
@NullMarked
public class PageInfoConnectionSecurityController implements PageInfoSubpageController {
    @JniType("::ConnectionSecurityControllerAndroid")
    public interface NativeConnectionSecurityControllerAndroid extends JniTypeToken {}

    private final PageInfoMainController mMainController;
    private final WebContents mWebContents;
    private final ConnectionSecurityView mView;
    private final PageInfoRowView mRowView;
    private @Nullable ConnectionSecurityView mActiveView;
    private final ConnectionSecurityView.ViewParams mViewParams;
    private final PageInfoControllerDelegate mDelegate;
    private final @Nullable String mContentPublisher;
    private @Nullable JniUniquePtr<NativeConnectionSecurityControllerAndroid>
            mNativeConnectionSecurityController;

    public PageInfoConnectionSecurityController(
            PageInfoMainController mainController,
            ConnectionSecurityView view,
            PageInfoRowView rowView,
            WebContents webContents,
            PageInfoControllerDelegate delegate,
            @Nullable String publisher) {
        mMainController = mainController;
        mView = view;
        mRowView = rowView;
        mWebContents = webContents;
        mDelegate = delegate;
        mContentPublisher = publisher;

        mViewParams = new ConnectionSecurityView.ViewParams();

        mNativeConnectionSecurityController =
                PageInfoConnectionSecurityControllerJni.get()
                        .init(this, mWebContents, mMainController.getSurface());
    }

    private void launchSubpage() {
        mMainController.recordAction(PageInfoAction.PAGE_INFO_SECURITY_DETAILS_OPENED);
        mMainController.launchSubpage(this);
    }

    @Override
    public @Nullable String getSubpageTitle() {
        return mView.getContext().getString(R.string.page_info_security_subpage_header);
    }

    @Override
    public View createViewForSubpage(ViewGroup parent) {
        mActiveView = new ConnectionSecurityView(mView.getContext(), null);
        mActiveView.setParams(mViewParams);
        return mActiveView;
    }

    @Override
    public @Nullable View getCurrentSubpageView() {
        return mActiveView;
    }

    @Override
    public void onSubpageRemoved() {
        if (mActiveView != null) {
            mActiveView.dismissCertificateViewer();
            mActiveView = null;
        }
    }

    private void loadIdentityInfo() {
        if (mNativeConnectionSecurityController == null) return;

        PageInfoConnectionSecurityControllerJni.get()
                .loadIdentityInfo(mNativeConnectionSecurityController);
    }

    /**
     * Called by PageInfoController to show a summary button in the PageInfo UI, which opens a
     * subpage displaying the full ConnectionSecurityView for the page.
     */
    public void showSecurityPageButton(String summary) {
        loadIdentityInfo();
        PageInfoRowView.ViewParams rowParams = new PageInfoRowView.ViewParams();
        String pdfMessage = mDelegate.getPdfPageConnectionMessage();
        if (mContentPublisher != null) {
            rowParams.title =
                    mRowView.getContext()
                            .getString(R.string.page_info_domain_hidden, mContentPublisher);
            rowParams.clickCallback = null;
            rowParams.iconResId = R.drawable.ic_lock_24dp;
        } else if (mDelegate.isShowingPaintPreviewPage()
                && mDelegate.getPaintPreviewPageConnectionMessage() != null) {
            rowParams.title = mDelegate.getPaintPreviewPageConnectionMessage();
            rowParams.clickCallback = null;
            rowParams.iconResId = R.drawable.ic_lock_24dp;
        } else if (mDelegate.getPdfPageType() != 0 && pdfMessage != null) {
            // If its a PDF page type, show the PDF message and don't allow clicking.
            rowParams.title = pdfMessage;
            rowParams.clickCallback = null;
            rowParams.iconResId = R.drawable.omnibox_info;
        } else {
            rowParams.title = summary;
            rowParams.clickCallback = this::launchSubpage;
            rowParams.iconResId = R.drawable.ic_lock_24dp;
        }
        rowParams.visible = rowParams.title != null;
        mRowView.setParams(rowParams);
        mMainController.updateConnectionWrapperVisibility();
    }

    /** Called by PageInfoController to show the security info directly within the PageInfo UI. */
    public void showSecurityInfo() {
        loadIdentityInfo();
        mActiveView = mView;
        mActiveView.setParams(mViewParams);
    }

    @CalledByNative
    public void setSecurityDescription(
            int iconResId,
            int iconTint,
            @JniType("std::u16string") String summary,
            @JniType("std::u16string") String details,
            boolean showResetDecisionsLabel,
            @JniType("std::vector<std::string>") byte[][] certChain,
            boolean isCert1Qwac,
            @JniType("std::vector<std::string>") byte[][] twoQwacCertChain,
            @JniType("std::u16string") String qwacIdentity) {
        mViewParams.iconResId = iconResId;
        mViewParams.iconTint = iconTint;

        if (mContentPublisher != null) {
            mViewParams.summary = "";
            mViewParams.details =
                    mView.getContext()
                            .getString(R.string.page_info_domain_hidden, mContentPublisher);
        } else if (mDelegate.isShowingPaintPreviewPage()
                && mDelegate.getPaintPreviewPageConnectionMessage() != null) {
            mViewParams.summary = "";
            mViewParams.details = mDelegate.getPaintPreviewPageConnectionMessage();
        } else if (mDelegate.getPdfPageType() != 0
                && mDelegate.getPdfPageConnectionMessage() != null) {
            mViewParams.summary = "";
            mViewParams.details = mDelegate.getPdfPageConnectionMessage();
            mViewParams.iconResId = R.drawable.omnibox_info;
        } else if (mDelegate.getOfflinePageConnectionMessage() != null) {
            mViewParams.summary = "";
            mViewParams.details = mDelegate.getOfflinePageConnectionMessage();
            mViewParams.iconResId = R.drawable.omnibox_info;
        } else {
            mViewParams.summary = summary;
            mViewParams.details = details;
        }
        if (showResetDecisionsLabel) {
            mViewParams.resetDecisionsCallback = this::resetCertDecision;
        }
        if (certChain.length != 0) {
            mViewParams.certChain = certChain;
        }
        mViewParams.isCert1Qwac = isCert1Qwac;
        if (twoQwacCertChain.length != 0) {
            mViewParams.twoQwacCertChain = twoQwacCertChain;
        }
        mViewParams.qwacIdentity = qwacIdentity;
        if (mActiveView != null) {
            mActiveView.setParams(mViewParams);
        }
    }

    @Override
    public void clearData() {}

    @Override
    public void updateRowIfNeeded() {}

    @Override
    public void updateSubpageIfNeeded() {}

    public void resetCertDecision() {
        if (mNativeConnectionSecurityController == null) return;

        PageInfoConnectionSecurityControllerJni.get()
                .resetCertDecisions(mNativeConnectionSecurityController);
        mMainController.dismiss();
    }

    public void destroy() {
        mView.dismissCertificateViewer();
        if (mActiveView != null) {
            mActiveView.dismissCertificateViewer();
            mActiveView = null;
        }
        if (mNativeConnectionSecurityController == null) return;
        mNativeConnectionSecurityController.destroy();
        mNativeConnectionSecurityController = null;
    }

    @NativeMethods
    public interface Natives {
        JniUniquePtr<NativeConnectionSecurityControllerAndroid> init(
                PageInfoConnectionSecurityController controller,
                @JniType("content::WebContents*") WebContents webContents,
                @PageInfoSurface int surface);

        void loadIdentityInfo(JniPtr<NativeConnectionSecurityControllerAndroid> self);

        void resetCertDecisions(JniPtr<NativeConnectionSecurityControllerAndroid> self);
    }
}
