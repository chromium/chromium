// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.components.page_info;

import static org.chromium.build.NullUtil.assumeNonNull;

import android.content.Context;
import android.content.Intent;
import android.provider.Browser;
import android.text.SpannableString;
import android.text.Spanned;
import android.text.TextUtils;
import android.text.method.LinkMovementMethod;
import android.view.LayoutInflater;
import android.view.View;
import android.view.View.OnClickListener;
import android.view.ViewGroup;
import android.widget.Button;
import android.widget.ImageView;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;

import androidx.appcompat.widget.AppCompatTextView;
import androidx.core.widget.ImageViewCompat;

import org.jni_zero.CalledByNative;
import org.jni_zero.JniPtr;
import org.jni_zero.JniType;
import org.jni_zero.JniTypeToken;
import org.jni_zero.JniUniquePtr;
import org.jni_zero.NativeMethods;

import org.chromium.base.Log;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.content_public.browser.LoadCommittedDetails;
import org.chromium.content_public.browser.WebContents;
import org.chromium.content_public.browser.WebContentsObserver;
import org.chromium.ui.modaldialog.DialogDismissalCause;
import org.chromium.ui.modaldialog.ModalDialogManager;
import org.chromium.ui.modaldialog.ModalDialogProperties;
import org.chromium.ui.modelutil.PropertyModel;
import org.chromium.ui.text.ChromeClickableSpan;
import org.chromium.ui.widget.ButtonCompat;

/** Java side of Android implementation of the page info UI. */
@NullMarked
public class ConnectionInfoView implements OnClickListener {
    @JniType("::ConnectionInfoViewAndroid")
    interface NativeConnectionInfoViewAndroid extends JniTypeToken {}

    private static final String TAG = "ConnectionInfoView";

    private static final String HELP_URL =
            "https://support.google.com/chrome?p=android_connection_info";

    private final Context mContext;
    private final ConnectionInfoDelegate mDelegate;
    private final LinearLayout mContainer;
    private final WebContents mWebContents;
    private final int mPaddingSides;
    private final int mPaddingVertical;
    private @Nullable JniUniquePtr<NativeConnectionInfoViewAndroid> mNativeConnectionInfoView;
    private final CertificateViewer mCertificateViewer;
    private @Nullable TextView mCertificateViewerTextView;
    private @Nullable TextView mMoreInfoLink;
    private @Nullable ViewGroup mCertificateLayout;
    private @Nullable ViewGroup mDescriptionLayout;
    private @Nullable Button mResetCertDecisionsButton;
    private @Nullable String mLinkUrl;

    /**
     * Delegate that embeds the ConnectionInfoView. Must call ConnectionInfoView::onDismiss when the
     * embedding view is removed.
     */
    interface ConnectionInfoDelegate {
        /** Called when the ConnectionInfoView is initialized */
        void onReady(ConnectionInfoView popup);

        /** Called in order to dismiss the dialog or page that is showing the ConnectionInfoView. */
        void dismiss(int actionOnContent);
    }

    private ConnectionInfoView(
            Context context,
            WebContents webContents,
            ConnectionInfoDelegate delegate,
            @PageInfoSurface int surface) {
        mContext = context;
        mDelegate = delegate;
        mWebContents = webContents;

        mCertificateViewer = new CertificateViewer(mContext);

        mContainer = new LinearLayout(mContext);
        mContainer.setOrientation(LinearLayout.VERTICAL);
        mPaddingSides =
                context.getResources().getDimensionPixelSize(R.dimen.page_info_popup_padding_sides);
        mPaddingVertical =
                context.getResources()
                        .getDimensionPixelSize(R.dimen.page_info_popup_padding_vertical);
        mContainer.setPadding(mPaddingSides, mPaddingVertical, mPaddingSides, 0);

        // This needs to come after other member initialization.
        mNativeConnectionInfoView = ConnectionInfoViewJni.get().init(this, mWebContents, surface);
    }

    /**
     * Adds certificate section, which contains an icon, a description and a label for certificate
     * info link.
     */
    @CalledByNative
    private void addCertificateSection(
            int iconId,
            @JniType("std::string") String description,
            @JniType("std::u16string") String label,
            int iconColorId) {
        View section = addSection(iconId, description, iconColorId);
        assert mCertificateLayout == null;
        mCertificateLayout = (ViewGroup) section.findViewById(R.id.connection_info_text_layout);
        if (!label.isEmpty()) {
            setCertificateViewer(label);
        }
    }

    /**
     * Adds Description section, which contains an icon, and a description. Most likely headline for
     * description is empty
     */
    @CalledByNative
    private void addDescriptionSection(
            int iconId, @JniType("std::string") String description, int iconColorId) {
        View section = addSection(iconId, description, iconColorId);
        assert mDescriptionLayout == null;
        mDescriptionLayout = section.findViewById(R.id.connection_info_text_layout);
    }

    private View addSection(int iconId, String description, int iconColorId) {
        View section = LayoutInflater.from(mContext).inflate(R.layout.connection_info, null);
        ImageView i = section.findViewById(R.id.connection_info_icon);
        if (iconId == 0) {
            assert iconColorId == 0;
            i.setVisibility(View.INVISIBLE);
        } else {
            i.setImageResource(iconId);
            ImageViewCompat.setImageTintList(i, mContext.getColorStateList(iconColorId));
        }

        TextView d = section.findViewById(R.id.connection_info_description);
        d.setText(description);
        if (TextUtils.isEmpty(description)) d.setVisibility(View.GONE);

        mContainer.addView(section);
        return section;
    }

    private void setCertificateViewer(String label) {
        assert mCertificateViewerTextView == null;
        mCertificateViewerTextView = new AppCompatTextView(mContext);

        SpannableString spannable = new SpannableString(label);
        var clickableSpan =
                new ChromeClickableSpan(
                        mContext,
                        (view) -> {
                            var certChain =
                                    CertificateChainHelper.getCertificateChain(mWebContents);
                            if (certChain != null) {
                                mCertificateViewer.showCertificateChain(certChain);
                            }
                        });
        spannable.setSpan(clickableSpan, 0, spannable.length(), Spanned.SPAN_INCLUSIVE_EXCLUSIVE);

        mCertificateViewerTextView.setText(spannable);
        mCertificateViewerTextView.setMovementMethod(LinkMovementMethod.getInstance());
        mCertificateViewerTextView.setPadding(0, mPaddingVertical, 0, 0);
        assumeNonNull(mCertificateLayout);
        mCertificateLayout.addView(mCertificateViewerTextView);
    }

    @CalledByNative
    private void addResetCertDecisionsButton(@JniType("std::u16string") String label) {
        assert mResetCertDecisionsButton == null;

        mResetCertDecisionsButton = new ButtonCompat(mContext, R.style.FilledButtonThemeOverlay);
        mResetCertDecisionsButton.setText(label);
        mResetCertDecisionsButton.setOnClickListener(this);

        LinearLayout container = new LinearLayout(mContext);
        container.setOrientation(LinearLayout.VERTICAL);
        container.addView(mResetCertDecisionsButton);
        container.setPadding(0, 0, 0, mPaddingSides);
        mContainer.addView(container);
    }

    @CalledByNative
    private void addMoreInfoLink(@JniType("std::string") String linkText) {
        mMoreInfoLink = new AppCompatTextView(mContext);
        mLinkUrl = HELP_URL;

        SpannableString spannable = new SpannableString(linkText);
        ChromeClickableSpan clickableSpan =
                new ChromeClickableSpan(
                        mContext,
                        (view) -> {
                            showConnectionSecurityInfo();
                        });
        spannable.setSpan(clickableSpan, 0, spannable.length(), Spanned.SPAN_INCLUSIVE_EXCLUSIVE);

        mMoreInfoLink.setText(spannable);
        mMoreInfoLink.setMovementMethod(LinkMovementMethod.getInstance());
        mMoreInfoLink.setPadding(0, mPaddingVertical, 0, 0);
        assumeNonNull(mDescriptionLayout);
        mDescriptionLayout.addView(mMoreInfoLink);
    }

    /** Displays the ConnectionInfoView. */
    @CalledByNative
    private void onReady() {
        mDelegate.onReady(this);
    }

    @Override
    public void onClick(View v) {
        if (mResetCertDecisionsButton == v && mNativeConnectionInfoView != null) {
            ConnectionInfoViewJni.get().resetCertDecisions(mNativeConnectionInfoView, mWebContents);
            mDelegate.dismiss(DialogDismissalCause.ACTION_ON_CONTENT);
        }
    }

    /** @return The view containing connection info. */
    public View getView() {
        return mContainer;
    }

    /** Called when the embedding view is removed. */
    public void onDismiss() {
        mCertificateViewer.dismiss();
        // Guard against double-free: onDismiss() can be called more than once if the dialog is
        // dismissed while a WebContentsObserver callback (e.g. webContentsDestroyed) also triggers
        // dismissal. Zero the pointer before calling destroy to prevent re-entrant calls.
        if (mNativeConnectionInfoView == null) return;
        JniUniquePtr<NativeConnectionInfoViewAndroid> nativePtr = mNativeConnectionInfoView;
        mNativeConnectionInfoView = null;
        nativePtr.destroy();
    }

    private void showConnectionSecurityInfo() {
        // TODO(crbug.com/40129299): We probably don't want to dismiss the new PageInfo UI here?
        mDelegate.dismiss(DialogDismissalCause.ACTION_ON_CONTENT);
        try {
            Intent i = Intent.parseUri(mLinkUrl, Intent.URI_INTENT_SCHEME);
            i.putExtra(Browser.EXTRA_CREATE_NEW_TAB, true);
            i.putExtra(Browser.EXTRA_APPLICATION_ID, mContext.getPackageName());
            mContext.startActivity(i);
        } catch (Exception ex) {
            // Do nothing intentionally.
            Log.w(TAG, "Bad URI %s", mLinkUrl, ex);
        }
    }

    static class ConnectionInfoDialogDelegate
            implements ConnectionInfoDelegate, ModalDialogProperties.Controller {
        private @Nullable ConnectionInfoView mPopup;
        private @Nullable PropertyModel mDialogModel;
        private final ModalDialogManager mModalDialogManager;
        private final WebContents mWebContents;
        private final WebContentsObserver mWebContentsObserver;

        ConnectionInfoDialogDelegate(
                ModalDialogManager modalDialogManager, WebContents webContents) {
            mModalDialogManager = modalDialogManager;
            mWebContents = webContents;
            mWebContentsObserver =
                    new WebContentsObserver(mWebContents) {
                        @Override
                        public void navigationEntryCommitted(LoadCommittedDetails details) {
                            // If a navigation is committed (e.g. from in-page redirect), the data
                            // we're showing is stale so dismiss the dialog.
                            dismiss(DialogDismissalCause.UNKNOWN);
                        }

                        @Override
                        public void webContentsDestroyed() {
                            dismiss(DialogDismissalCause.UNKNOWN);
                        }
                    };
        }

        @Override
        public void onClick(PropertyModel model, int buttonType) {}

        @Override
        public void dismiss(@DialogDismissalCause int dismissalCause) {
            mModalDialogManager.dismissDialog(mDialogModel, dismissalCause);
        }

        @Override
        public void onDismiss(PropertyModel model, @DialogDismissalCause int dismissalCause) {
            assumeNonNull(mPopup);
            mPopup.onDismiss();
            mWebContentsObserver.observe(null);
            mDialogModel = null;
        }

        @Override
        public void onReady(ConnectionInfoView popup) {
            mPopup = popup;
            ScrollView scrollView = new ScrollView(popup.mContext);
            scrollView.addView(popup.getView());

            mDialogModel =
                    new PropertyModel.Builder(ModalDialogProperties.ALL_KEYS)
                            .with(ModalDialogProperties.CONTROLLER, this)
                            .with(ModalDialogProperties.CUSTOM_VIEW, scrollView)
                            .with(ModalDialogProperties.CANCEL_ON_TOUCH_OUTSIDE, true)
                            .build();

            mModalDialogManager.showDialog(
                    mDialogModel, ModalDialogManager.ModalDialogType.APP, true);
        }
    }

    /**
     * Shows a connection info dialog for the provided WebContents.
     *
     * The popup adds itself to the view hierarchy which owns the reference while it's
     * visible.
     *
     * @param context Context which is used for launching a dialog.
     * @param webContents The WebContents for which to show website information
     */
    public static void show(
            Context context, WebContents webContents, ModalDialogManager modalDialogManager) {
        new ConnectionInfoView(
                context,
                webContents,
                new ConnectionInfoDialogDelegate(modalDialogManager, webContents),
                PageInfoSurface.DEFAULT);
    }

    public static ConnectionInfoView create(
            Context context,
            WebContents webContents,
            ConnectionInfoDelegate delegate,
            @PageInfoSurface int surface) {
        return new ConnectionInfoView(context, webContents, delegate, surface);
    }

    @NativeMethods
    interface Natives {
        JniUniquePtr<NativeConnectionInfoViewAndroid> init(
                ConnectionInfoView popup,
                @JniType("content::WebContents*") WebContents webContents,
                @PageInfoSurface int surface);

        void resetCertDecisions(
                JniPtr<NativeConnectionInfoViewAndroid> self, WebContents webContents);
    }
}
