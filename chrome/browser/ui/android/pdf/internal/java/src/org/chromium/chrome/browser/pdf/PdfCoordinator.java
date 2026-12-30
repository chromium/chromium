// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.pdf;

import android.annotation.SuppressLint;
import android.app.Activity;
import android.content.ActivityNotFoundException;
import android.content.ContentResolver;
import android.content.Context;
import android.content.Intent;
import android.database.Cursor;
import android.database.SQLException;
import android.graphics.RectF;
import android.net.Uri;
import android.os.Bundle;
import android.os.ParcelFileDescriptor;
import android.os.SystemClock;
import android.provider.OpenableColumns;
import android.system.Os;
import android.text.TextUtils;
import android.text.format.Formatter;
import android.util.SparseArray;
import android.view.KeyEvent;
import android.view.LayoutInflater;
import android.view.View;
import android.view.ViewGroup;
import android.widget.EditText;
import android.widget.ImageButton;
import android.widget.ProgressBar;
import android.widget.TextView;

import androidx.annotation.IntDef;
import androidx.annotation.StringRes;
import androidx.annotation.VisibleForTesting;
import androidx.appcompat.app.AlertDialog;
import androidx.fragment.app.Fragment;
import androidx.fragment.app.FragmentActivity;
import androidx.fragment.app.FragmentManager;
import androidx.fragment.app.FragmentTransaction;
import androidx.pdf.PdfDocument;
import androidx.pdf.PdfDocument.PageInfo;
import androidx.pdf.PdfPoint;
import androidx.pdf.PdfSandboxHandle;
import androidx.pdf.PdfWriteHandle;
import androidx.pdf.SandboxedPdfLoader;
import androidx.pdf.content.ExternalLink;
import androidx.pdf.ink.EditablePdfViewerFragment;
import androidx.pdf.ink.model.ApplyInProgressException;
import androidx.pdf.ink.state.PdfEditMode;
import androidx.pdf.view.PdfView;
import androidx.pdf.view.search.PdfSearchView;

import kotlin.Lazy;
import kotlin.Unit;
import kotlin.coroutines.Continuation;
import kotlin.coroutines.CoroutineContext;
import kotlin.coroutines.EmptyCoroutineContext;
import kotlin.coroutines.intrinsics.IntrinsicsKt;

import org.json.JSONException;
import org.json.JSONObject;

import org.chromium.base.BundleUtils;
import org.chromium.base.ContextUtils;
import org.chromium.base.FileUtils;
import org.chromium.base.Log;
import org.chromium.base.MathUtils;
import org.chromium.base.ObserverList;
import org.chromium.base.PackageUtils;
import org.chromium.base.ResettersForTesting;
import org.chromium.base.ThreadUtils;
import org.chromium.base.TriState;
import org.chromium.base.task.PostTask;
import org.chromium.base.task.TaskTraits;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.pdf.PdfUtils.PdfHyperlinkClickResult;
import org.chromium.chrome.browser.pdf.PdfUtils.PdfLoadResult;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.ui.native_page.BeforeUnloadCallback;
import org.chromium.chrome.browser.ui.native_page.NativePageHost;
import org.chromium.chrome.modules.on_demand.OnDemandModule;
import org.chromium.components.browser_ui.styles.ChromeColors;
import org.chromium.components.embedder_support.util.UrlConstants;
import org.chromium.content_public.browser.LoadUrlParams;
import org.chromium.ui.base.MimeTypeUtils;
import org.chromium.ui.base.PageTransition;
import org.chromium.ui.modaldialog.DialogDismissalCause;
import org.chromium.ui.modaldialog.ModalDialogManager;
import org.chromium.ui.modaldialog.ModalDialogManager.ModalDialogType;
import org.chromium.ui.modaldialog.ModalDialogManagerHolder;
import org.chromium.ui.modaldialog.ModalDialogProperties;
import org.chromium.ui.modelutil.PropertyModel;
import org.chromium.ui.widget.Toast;
import org.chromium.url.GURL;
import org.chromium.url.Origin;

import java.io.File;
import java.io.FileDescriptor;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.OutputStream;
import java.lang.annotation.Retention;
import java.lang.annotation.RetentionPolicy;
import java.lang.ref.WeakReference;
import java.lang.reflect.Field;
import java.lang.reflect.Method;
import java.lang.reflect.Modifier;
import java.text.DateFormat;
import java.util.Date;
import java.util.Locale;
import java.util.Set;
import java.util.concurrent.atomic.AtomicBoolean;
import java.util.concurrent.atomic.AtomicInteger;
import java.util.function.Consumer;

/**
 * The class responsible for setting up PdfPage.
 *
 * <p>Lint suppression for NewApi is added because we are using EditablePdfViewerFragment and inline
 * pdf support is enabled via PdfUtils#shouldOpenPdfInline.
 */
@SuppressLint("NewApi")
@NullMarked
public class PdfCoordinator
        implements PdfCoordinatorInterface, PdfActionsDelegate, PdfToolbarActionsDelegate {
    private static final String TAG = "PdfCoordinator";
    private static final String ACTION_ANNOTATE = "android.intent.action.ANNOTATE";
    private static final int PAGE_TRANSITION_TYPE = PageTransition.LINK;

    // PDF link annotations are untrusted input (ISO 32000-1 §12.6.4.7 leaves scheme policy
    // to the viewer). Restrict to schemes that have a meaningful web-navigation or
    // communication semantic, mirroring the defaults used by pdf.js
    // (PDFLinkService.getAnchorUrl) and Adobe Reader's Trust Manager. Blocks dangerous
    // schemes such as javascript:, data:, file:, content:, intent:, chrome:, devtools:.
    private static final Set<String> ALLOWED_LINK_SCHEMES =
            Set.of("http", "https", "mailto", "tel", "ftp");
    private static final float POINTS_PER_INCH = 72.0f;
    private static final float MM_PER_INCH = 25.4f;

    static final String JSON_KEY_FILE_METADATA = "file_metadata";
    static final String JSON_KEY_FILE_URI = "file_uri";
    static final String JSON_KEY_MIME_TYPE = "mime_type";
    static final String JSON_KEY_FILE_NAME = "file_name";
    static final String JSON_KEY_IS_WORK_PROFILE = "is_work_profile";

    /**
     * The timestamp when the last pdf document starts to load. Used to calculate the elapsed time
     * between two pdf loads.
     */
    private static long sLastPdfLoadTimestamp;

    private static boolean sSkipLoadPdfForTesting;

    private final Activity mActivity;
    private final FragmentManager mFragmentManager;
    private final View mView;

    /** ProgressBar to be shown during PDF download. */
    private final ProgressBar mProgressBar;

    private final NativePageHost mNativePageHost;

    private final String mTabId;
    private String mTitle;

    /** The URL the user is currently visiting (updates instantly on navigation). */
    private String mUrl;

    /** The URL of the currently loaded document (updates after download). */
    private @Nullable String mLoadedUrl;

    private final boolean mIsIncognito;
    private @TriState int mIsFitToPageActive;
    private float mLastFitZoom = -1f;

    /** A unique id to identity the FragmentContainerView in the current PdfPage. */
    final int mFragmentContainerViewId;

    @SuppressWarnings("UnusedVariable")
    private @Nullable PdfSelectionCoordinator mPdfSelectionCoordinator;

    private final @Nullable PdfToolbarCoordinator mToolbarCoordinator;

    private final PdfFragmentViewTracker mPdfFragmentViewTracker;

    /** The filepath of the pdf. It is null before download complete. */
    private volatile @Nullable String mPdfFilePath;

    /** Uri of the pdf document. Generated when the pdf is ready to load. */
    private @Nullable Uri mUri;

    /** A PdfSandboxHandle representing the active pdf session. */
    private @Nullable PdfSandboxHandle mPdfSandboxHandle;

    private @Nullable AlertDialog mAlertDialog;

    /**
     * Whether the pdf has been loaded, despite of success or failure, for the current mUri. This is
     * used to ensure we load the pdf at most once. If mUri was updated, this is reset to false.
     */
    private boolean mIsPdfLoaded;

    /**
     * Whether a PDF file path is ready to be loaded once the view attaches. Cleared once a load is
     * initiated or fails, or when the load state is reset.
     */
    private boolean mHasPendingLoad;

    /**
     * Incremented whenever the fragment's currently rendered document is superseded (when {@link
     * #onUrlChanged} retargets the page or a restored fragment belonged to a different URL).
     * PdfViewerFragment ignores a null document URI, so the fragment keeps rendering the previous
     * document until the next one is loaded. Callbacks from that superseded document are ignored
     * while this differs from {@link #mLoadedDocumentGeneration}.
     */
    private int mDocumentGeneration;

    /** The {@link #mDocumentGeneration} of the document last loaded into the fragment. */
    private int mLoadedDocumentGeneration;

    /**
     * The URL of the document currently rendered by {@link #mChromePdfViewerFragment}, retained
     * across {@link #onUrlChanged} since PdfViewerFragment ignores {@code setDocumentUri(null)}.
     */
    private @Nullable String mRenderedDocumentUrl;

    /**
     * Whether any edits have been applied to the currently loaded PDF document. Reset when loading
     * a document, discarding changes, or resetting load state.
     */
    private boolean mHasMadeAnyChanges;

    /**
     * Whether mChromePdfViewerFragment was restored from FragmentManager rather than newly created.
     * Used to record URI-match metrics on the next load, then cleared (or cleared when the load
     * state is reset).
     */
    private boolean mIsFragmentRestored;

    boolean mIsInitialZoomPass = true;
    private boolean mIsDefaultZoomPending;

    private int mFindInPageCount;

    private boolean mEditButtonVisible = true;

    @VisibleForTesting public ChromePdfViewerFragment mChromePdfViewerFragment;
    private final Tab mTab;
    private @Nullable PropertyModel mModalDialogModel;
    private @Nullable Runnable mAlertDialogCancelRunnable;

    @IntDef({
        PostSaveAction.NONE,
        PostSaveAction.DOWNLOAD,
        PostSaveAction.PRINT,
    })
    @Retention(RetentionPolicy.SOURCE)
    private @interface PostSaveAction {
        int NONE = 0;
        int DOWNLOAD = 1;
        int PRINT = 2;
    }

    private boolean mIsSaveInProgress;
    private @PostSaveAction int mPostSaveAction;
    private @Nullable Runnable mPendingPrintRunnable;
    private volatile boolean mIsDestroyed;

    /**
     * Incremented whenever a new save starts or an in-flight save is invalidated (e.g. {@link
     * #resetPendingSaveState}, {@link #discardChanges}, {@link #resetLoadState}, {@link
     * #performReload}, or {@link #destroy}). Stale save callbacks carrying an older generation are
     * dropped and their temporary outputs cleaned up.
     */
    private final AtomicInteger mSaveGeneration = new AtomicInteger();

    private boolean mIsEditModeActive;
    private final ObserverList<Observer> mObservers = new ObserverList<>();
    private final BeforeUnloadCallback mBeforeUnloadCallback =
            new BeforeUnloadCallback() {
                @Override
                public boolean handleBeforeUnload(Runnable onProceed, Runnable onCancel) {
                    if (hasChanges()) {
                        showLeaveConfirmationDialog(onProceed, onCancel);
                        return true;
                    }
                    return false;
                }
            };

    /**
     * Creates a PdfCoordinator for the PdfPage.
     *
     * @param host A NativePageHost to load urls.
     * @param profile The current Profile.
     * @param activity The current Activity.
     * @param filepath The pdf filepath.
     * @param title The pdf title.
     * @param tab The tab.
     * @param url The url of the pdf.
     */
    public PdfCoordinator(
            NativePageHost host,
            Profile profile,
            Activity activity,
            @Nullable String filepath,
            String title,
            Tab tab,
            String url,
            PdfFragmentViewTracker pdfFragmentViewTracker) {
        mActivity = activity;
        mTab = tab;
        mTabId = String.valueOf(tab.getId());
        mNativePageHost = host;
        mIsIncognito = profile.isOffTheRecord();
        mTitle = title;
        mUrl = url;
        Context contextForInflation =
                BundleUtils.createContextForInflation(activity, OnDemandModule.SPLIT_NAME);
        mView = LayoutInflater.from(contextForInflation).inflate(R.layout.pdf_page, null);
        mPdfFragmentViewTracker = pdfFragmentViewTracker;
        mProgressBar = mView.findViewById(R.id.progress_bar);
        mView.setBackgroundColor(
                ChromeColors.getPrimaryBackgroundColor(activity, profile.isOffTheRecord()));
        mView.addOnAttachStateChangeListener(
                new View.OnAttachStateChangeListener() {
                    @Override
                    public void onViewAttachedToWindow(View view) {
                        // Post to avoid modifying view hierarchy during attachment traversal.
                        view.post(() -> loadPdfFile());
                    }

                    @Override
                    public void onViewDetachedFromWindow(View view) {}
                });
        boolean reuseFragment = PdfUtils.isReuseFragmentEnabled();
        if (reuseFragment) {
            relocateMisplacedFragmentViews();
            mFragmentContainerViewId = R.id.pdf_fragment_container;
        } else {
            View fragmentContainerView = mView.findViewById(R.id.pdf_fragment_container);
            if (fragmentContainerView != null) {
                mFragmentContainerViewId = View.generateViewId();
                fragmentContainerView.setId(mFragmentContainerViewId);
            } else {
                mFragmentContainerViewId = R.id.pdf_fragment_container;
            }
        }
        mFragmentManager = ((FragmentActivity) activity).getSupportFragmentManager();
        boolean restoredPathMatchesUrl = false;
        Fragment fragment = mFragmentManager.findFragmentByTag(mTabId);
        if (fragment != null) {
            if (reuseFragment) {
                mChromePdfViewerFragment = (ChromePdfViewerFragment) fragment;
                mIsFragmentRestored = true;
                mChromePdfViewerFragment.setPagesPerRow(false);
                String restoredLoadedUrl = mChromePdfViewerFragment.getLoadedUrl();
                boolean shouldDiscardRestoredFragment =
                        restoredLoadedUrl != null
                                ? !PdfUtils.isPdfUrlMatch(restoredLoadedUrl, url)
                                : filepath == null;
                if (shouldDiscardRestoredFragment) {
                    // The restored fragment belongs to a different PDF URL (or cannot be
                    // attributed to this URL while a download is pending); discard its stale
                    // document state rather than binding the old file under the new URL.
                    mDocumentGeneration++;
                    mChromePdfViewerFragment.setFilePath(null);
                    mChromePdfViewerFragment.setFileName(null);
                    mChromePdfViewerFragment.setLoadedUrl(null);
                    mChromePdfViewerFragment.resetPositionState();
                    if (mChromePdfViewerFragment.isAdded()) {
                        mChromePdfViewerFragment.enableFormFillingEditModeForResetIfNeeded();
                        mChromePdfViewerFragment.setEditModeEnabled(false);
                        mChromePdfViewerFragment.setDocumentUri(null);
                    }
                    mChromePdfViewerFragment.setIsEditModeFromToolbar(false);
                    mChromePdfViewerFragment.clearInitialFormFillingStateInViewModel();
                    mPdfFilePath = filepath;
                    View fragmentContainerView = mView.findViewById(mFragmentContainerViewId);
                    if (fragmentContainerView != null) {
                        fragmentContainerView.setVisibility(View.INVISIBLE);
                    }
                } else {
                    if (mPdfFilePath == null) {
                        String restoredFilePath = mChromePdfViewerFragment.getFilePath();
                        mPdfFilePath =
                                isUsableRestoredFilePath(restoredFilePath)
                                        ? restoredFilePath
                                        : filepath;
                    }
                    restoredPathMatchesUrl = restoredLoadedUrl != null && mPdfFilePath != null;
                    if (restoredPathMatchesUrl) {
                        mRenderedDocumentUrl = restoredLoadedUrl;
                    }
                    String restoredFileName = mChromePdfViewerFragment.getFileName();
                    if (mTitle == null && restoredFileName != null) mTitle = restoredFileName;
                }
                if (mPdfFilePath != null) {
                    mHasPendingLoad = true;
                } else {
                    mProgressBar.setVisibility(View.VISIBLE);
                }
                if (mUri == null && mPdfFilePath != null) {
                    mUri = PdfUtils.getContentUri(mPdfFilePath, mTitle, mTabId, mIsIncognito);
                }
            } else {
                mFragmentManager.beginTransaction().remove(fragment).commitAllowingStateLoss();
            }
        }

        if (mChromePdfViewerFragment == null) {
            mChromePdfViewerFragment = new ChromePdfViewerFragment(this);
            mChromePdfViewerFragment.setViewTag(mTabId);
            mChromePdfViewerFragment.setInitialPageNumber(PdfUtils.getPageNumberFromUrl(url));
            // Start pdf library initialization. This prepares pdf resources ahead of time, so that
            // pdf could be loaded faster when documentUri is set.
            mPdfSandboxHandle = SandboxedPdfLoader.startInitialization(activity);
            // PDF is downloading when the filepath is null.
            if (filepath == null) {
                mProgressBar.setVisibility(View.VISIBLE);
            }
            loadPdfFile(filepath);
        }
        if (PdfUtils.isInlinePdfV2Enabled()) {
            // Hide until zoom stabilizes at 100%.
            mView.findViewById(mFragmentContainerViewId).setVisibility(View.INVISIBLE);
            mToolbarCoordinator = new PdfToolbarCoordinator(mView, this);
        } else {
            mToolbarCoordinator = null;
        }

        if (reuseFragment && fragment != null) {
            mChromePdfViewerFragment.setDelegate(this);
        }
        mTab.getUserDataHost().setUserData(BeforeUnloadCallback.class, mBeforeUnloadCallback);
        if (filepath != null || restoredPathMatchesUrl) {
            mLoadedUrl = url;
        }
    }

    private void relocateMisplacedFragmentViews() {
        ViewGroup container = mView.findViewById(R.id.pdf_fragment_container);
        if (container.getChildCount() > 0) {
            mPdfFragmentViewTracker.maybeRelocateViews(container, mTabId);
        } else {
            container.setOnHierarchyChangeListener(
                    new ViewGroup.OnHierarchyChangeListener() {
                        @Override
                        public void onChildViewAdded(View parent, View child) {
                            mPdfFragmentViewTracker.maybeRelocateViews(container, mTabId);
                        }

                        @Override
                        public void onChildViewRemoved(View parent, View child) {}
                    });
        }
    }

    /** The class responsible for rendering pdf document. */
    public static class ChromePdfViewerFragment extends EditablePdfViewerFragment {

        static final String KEY_VIEW_TAG = "view_tag";
        static final String KEY_SAVED_PAGE_INDEX = "saved_page_index";
        static final String KEY_SAVED_ZOOM = "saved_zoom";
        static final String KEY_RESTORE_POSITION_PENDING = "restore_position_pending";
        static final String KEY_IS_EDIT_MODE_FROM_TOOLBAR = "is_edit_mode_from_toolbar";
        private static final String KEY_FILE_PATH = "file_path";
        private static final String KEY_FILE_NAME = "file_name";
        private static final String KEY_LOADED_URL = "loaded_url";
        static final String KEY_INITIAL_PAGE_NUMBER = "initial_page_number";
        static final String KEY_HAS_SCROLLED_TO_INITIAL_PAGE = "has_scrolled_to_initial_page";
        private static @Nullable Field sPdfViewMinZoomField;
        private static @Nullable Field sPdfViewMaxZoomField;
        private static @Nullable Field sFormWidgetInfoUpdatedListenerField;
        private static @Nullable Method sGetDocumentViewModelMethod;
        private static @Nullable Field sDocumentViewModelDelegateField;
        private static @Nullable Field sPdfEditModeFlowField;
        private static @Nullable Method sSetInitialFormFillingStateMethod;
        private volatile @Nullable PdfActionsDelegate mDelegate;

        private static final int NO_SAVE_GENERATION = -1;
        private static final int STALE_SAVE_GENERATION = -2;
        private int mPendingSaveGeneration = NO_SAVE_GENERATION;
        private @Nullable PdfActionsDelegate mPendingSaveDelegate;
        private int mDeferredSaveGeneration = NO_SAVE_GENERATION;
        private @Nullable PdfActionsDelegate mDeferredSaveDelegate;
        private @Nullable Object mDocumentViewModelForTesting;
        @VisibleForTesting @Nullable PdfView mPdfView;
        @VisibleForTesting boolean mIsPdfViewSetup;

        @Nullable private String mViewTag;

        /**
         * The 0-based index of the current page calculated from viewport changes, or -1 if no
         * viewport update has been observed yet.
         */
        private int mCurrentPageIndex = -1;

        /**
         * The zoom level observed on the last viewport change, or -1f if no viewport update has
         * been observed yet.
         */
        private float mCurrentZoom = -1f;

        private int mSavedPageIndex = -1;
        private float mSavedZoom = -1f;
        private boolean mRestorePositionPending;
        private boolean mIsRestorePositionPosted;
        private @Nullable View mToolBoxView;
        private @Nullable ViewGroup mContainerView;
        private int mOriginalIndex;
        private boolean mShowToolBoxView = true;
        private boolean mTwoPagesPerRowEnabled;
        private boolean mIsEditModeFromToolbar;
        private boolean mHasRecordedEditFabAction;
        @Nullable private String mFilePath;
        @Nullable private String mFileName;
        @Nullable private String mLoadedUrl;

        /** The 1-based page number to open initially, or 0 if none. */
        private int mInitialPageNumber;

        /** Whether the initial page navigation has already been applied. */
        private boolean mHasScrolledToInitialPage;

        /** Listener used to defer the initial page navigation until content is ready. */
        private PdfView.@Nullable OnFirstContentLoadListener mFirstContentLoadListener;

        void setInitialPageNumber(int pageNumber) {
            mInitialPageNumber = pageNumber;
        }

        public void setPdfViewForTesting(PdfView pdfView) {
            this.mPdfView = pdfView;
            mIsPdfViewSetup = false;
            mCurrentPageIndex = -1;
            mCurrentZoom = -1f;
            mIsRestorePositionPosted = false;
            maybeRemoveFormEditModeListener();
            maybeSetupPdfView();
        }

        @VisibleForTesting
        void setDocumentViewModelForTesting(@Nullable Object viewModel) {
            mDocumentViewModelForTesting = viewModel;
        }

        public void setIsEditModeFromToolbar(boolean isFromToolbar) {
            mIsEditModeFromToolbar = isFromToolbar;
            if (!isFromToolbar) {
                mHasRecordedEditFabAction = false;
            }
        }

        public boolean isEditModeFromToolbar() {
            return mIsEditModeFromToolbar;
        }

        public void setFormFillingEnabled(boolean enabled) {
            if (mPdfView != null) {
                mPdfView.setFormFillingEnabled(enabled);
            }
        }

        private static @Nullable Method getDocumentViewModelMethod() {
            if (sGetDocumentViewModelMethod != null) {
                return sGetDocumentViewModelMethod;
            }
            try {
                Method method =
                        EditablePdfViewerFragment.class.getDeclaredMethod("getDocumentViewModel");
                method.setAccessible(true);
                sGetDocumentViewModelMethod = method;
                return method;
            } catch (NoSuchMethodException e) {
                for (Method m : EditablePdfViewerFragment.class.getDeclaredMethods()) {
                    if (m.getParameterCount() == 0
                            && Modifier.isProtected(m.getModifiers())
                            && m.getReturnType() != Void.TYPE
                            && !m.getReturnType().isPrimitive()) {
                        m.setAccessible(true);
                        sGetDocumentViewModelMethod = m;
                        return m;
                    }
                }
            }
            return null;
        }

        private @Nullable Object getEditableDocumentViewModel() {
            if (mDocumentViewModelForTesting != null) {
                return mDocumentViewModelForTesting;
            }
            if (!isAdded()) {
                return null;
            }
            try {
                Method method = getDocumentViewModelMethod();
                if (method != null) {
                    return method.invoke(this);
                }
                if (sDocumentViewModelDelegateField == null) {
                    for (Field f : EditablePdfViewerFragment.class.getDeclaredFields()) {
                        if (Lazy.class.isAssignableFrom(f.getType())) {
                            f.setAccessible(true);
                            sDocumentViewModelDelegateField = f;
                            break;
                        }
                    }
                }
                if (sDocumentViewModelDelegateField != null) {
                    Lazy<?> lazy = (Lazy<?>) sDocumentViewModelDelegateField.get(this);
                    if (lazy != null) {
                        return lazy.getValue();
                    }
                }
            } catch (ReflectiveOperationException | RuntimeException e) {
                Log.w(TAG, "Failed to get EditableDocumentViewModel", e);
            }
            return null;
        }

        private static @Nullable Field getPdfEditModeFlowField(Object viewModel) {
            Class<?> viewModelClass = viewModel.getClass();
            if (sPdfEditModeFlowField != null
                    && sPdfEditModeFlowField.getDeclaringClass().isAssignableFrom(viewModelClass)) {
                return sPdfEditModeFlowField;
            }
            try {
                Field flowField = viewModelClass.getDeclaredField("_pdfEditModeFlow");
                flowField.setAccessible(true);
                sPdfEditModeFlowField = flowField;
                return flowField;
            } catch (NoSuchFieldException e) {
                for (Field f : viewModelClass.getDeclaredFields()) {
                    if (Modifier.isStatic(f.getModifiers())) {
                        continue;
                    }
                    try {
                        f.setAccessible(true);
                        Object candidate = f.get(viewModel);
                        if (candidate == null) {
                            continue;
                        }
                        Method getValueMethod = candidate.getClass().getMethod("getValue");
                        getValueMethod.setAccessible(true);
                        Object currentVal = getValueMethod.invoke(candidate);
                        if (currentVal instanceof PdfEditMode) {
                            candidate.getClass().getMethod("setValue", Object.class);
                            sPdfEditModeFlowField = f;
                            return f;
                        }
                    } catch (ReflectiveOperationException | RuntimeException ignored) {
                    }
                }
            }
            return null;
        }

        private void setPdfEditModeFlowValue(PdfEditMode mode) {
            Object viewModel = getEditableDocumentViewModel();
            if (viewModel == null) {
                return;
            }
            try {
                Field flowField = getPdfEditModeFlowField(viewModel);
                if (flowField == null) {
                    return;
                }
                Object flow = flowField.get(viewModel);
                if (flow != null) {
                    Method setValueMethod = flow.getClass().getMethod("setValue", Object.class);
                    setValueMethod.setAccessible(true);
                    setValueMethod.invoke(flow, mode);
                }
            } catch (ReflectiveOperationException | RuntimeException e) {
                Log.w(TAG, "Failed to update PDF edit mode flow state", e);
            }
        }

        void resetFormFillingEditModeIfNeeded() {
            if (!isEditModeEnabled()) {
                return;
            }
            setPdfEditModeFlowValue(PdfEditMode.Disabled.INSTANCE);
        }

        void enableFormFillingEditModeForResetIfNeeded() {
            try {
                if (isEditModeEnabled() || !hasUnsavedChanges()) {
                    return;
                }
            } catch (IllegalStateException e) {
                return;
            }
            setPdfEditModeFlowValue(
                    new PdfEditMode.Enabled(PdfEditMode.EDITING_JOURNEY_FORM_FILLING));
        }

        private static @Nullable Method getSetInitialFormFillingStateMethod(
                Class<?> viewModelClass) {
            if (sSetInitialFormFillingStateMethod != null
                    && sSetInitialFormFillingStateMethod
                            .getDeclaringClass()
                            .isAssignableFrom(viewModelClass)) {
                return sSetInitialFormFillingStateMethod;
            }
            try {
                Method method =
                        viewModelClass.getDeclaredMethod(
                                "setInitialFormFillingEnabledState$pdf_ink", Boolean.class);
                method.setAccessible(true);
                sSetInitialFormFillingStateMethod = method;
                return method;
            } catch (NoSuchMethodException e) {
                for (Method m : viewModelClass.getDeclaredMethods()) {
                    if (m.getParameterCount() == 1
                            && m.getParameterTypes()[0] == Boolean.class
                            && m.getReturnType() == Void.TYPE) {
                        m.setAccessible(true);
                        sSetInitialFormFillingStateMethod = m;
                        return m;
                    }
                }
            }
            return null;
        }

        void clearInitialFormFillingStateInViewModel() {
            Object viewModel = getEditableDocumentViewModel();
            if (viewModel == null) {
                return;
            }
            try {
                Method method = getSetInitialFormFillingStateMethod(viewModel.getClass());
                if (method != null) {
                    method.invoke(viewModel, new Object[] {null});
                }
            } catch (ReflectiveOperationException | RuntimeException e) {
                Log.w(TAG, "Failed to clear initialFormFillingEnabledState", e);
            }
        }

        private static @Nullable Field getFormWidgetInfoUpdatedListenerField() {
            if (sFormWidgetInfoUpdatedListenerField != null) {
                return sFormWidgetInfoUpdatedListenerField;
            }
            try {
                Field field =
                        EditablePdfViewerFragment.class.getDeclaredField(
                                "onFormWidgetInfoUpdatedListener");
                field.setAccessible(true);
                sFormWidgetInfoUpdatedListenerField = field;
                return field;
            } catch (NoSuchFieldException e) {
                for (Field f : EditablePdfViewerFragment.class.getDeclaredFields()) {
                    if (PdfView.OnFormWidgetInfoUpdatedListener.class.isAssignableFrom(
                            f.getType())) {
                        f.setAccessible(true);
                        sFormWidgetInfoUpdatedListenerField = f;
                        return f;
                    }
                }
            }
            return null;
        }

        private void maybeRemoveFormEditModeListener() {
            if (!PdfUtils.isInlinePdfV2Enabled()) {
                return;
            }
            try {
                PdfView pdfView = mPdfView;
                if (pdfView == null) {
                    // Fallback to getPdfView() when mPdfView has not been cached via
                    // onPdfViewCreated() yet (e.g. when super.onViewCreated() is shadowed in
                    // unit tests).
                    try {
                        pdfView = getPdfView();
                    } catch (RuntimeException ignored) {
                    }
                }
                if (pdfView == null) {
                    return;
                }
                Field field = getFormWidgetInfoUpdatedListenerField();
                if (field != null) {
                    PdfView.OnFormWidgetInfoUpdatedListener listener =
                            (PdfView.OnFormWidgetInfoUpdatedListener) field.get(this);
                    if (listener != null) {
                        pdfView.removeOnFormWidgetInfoUpdatedListener(listener);
                    }
                }
            } catch (ReflectiveOperationException | RuntimeException e) {
                Log.e(TAG, "Failed to remove onFormWidgetInfoUpdatedListener", e);
            }
        }

        @Override
        public void onPdfViewCreated(PdfView pdfView) {
            super.onPdfViewCreated(pdfView);
            mPdfView = pdfView;
            mIsPdfViewSetup = false;
            mCurrentPageIndex = -1;
            mCurrentZoom = -1f;
            mIsRestorePositionPosted = false;

            pdfView.setOnKeyListener(this::handleFindInPageKey);

            if (getView() != null && mViewTag != null) {
                getView().setTag(mViewTag);
            }
            if (PdfUtils.isInlinePdfV2Enabled()) {
                pdfView.setFormFillingEnabled(
                        PdfUtils.isInlinePdfV2FormFillingEnabled() && !mIsEditModeFromToolbar);
            }
            maybeSetupPdfView();
        }

        @VisibleForTesting
        boolean handleFindInPageKey(View v, int keyCode, KeyEvent event) {
            if (keyCode == KeyEvent.KEYCODE_F && event.hasModifiers(KeyEvent.META_CTRL_ON)) {
                if (event.getAction() == KeyEvent.ACTION_DOWN && event.getRepeatCount() == 0) {
                    if (mDelegate != null) {
                        mDelegate.findInPage();
                    }
                }
                return true;
            }
            return false;
        }

        private void maybeSetupPdfView() {
            if (!PdfUtils.isInlinePdfV2Enabled()
                    || mDelegate == null
                    || mPdfView == null
                    || mIsPdfViewSetup) {
                return;
            }
            mIsPdfViewSetup = true;
            mDelegate.loadPdfSelectionCoordinator(mPdfView);
            final PdfView capturedView = mPdfView;
            final PdfActionsDelegate delegate = mDelegate;

            // When the delegate is attached after the fragment was restored by FragmentManager,
            // the PDF document may already be loaded. Trigger the callbacks immediately if so.
            if (capturedView.getPdfDocument() != null) {
                maybeRestorePosition();
                notifyDocumentLoaded(delegate, capturedView.getPdfDocument());
                delegate.onViewportChanged(
                        capturedView.getFirstVisiblePage(), capturedView.getZoom());
            }

            // Add a persistent listener to track page changes.
            capturedView.addOnViewportChangedListener(
                    (firstVisiblePage, visiblePagesCount, pageLocations, zoomLevel) -> {
                        maybeRestorePosition();
                        int currentPage =
                                calculateCurrentPage(capturedView, firstVisiblePage, pageLocations);
                        if (!mRestorePositionPending) {
                            mCurrentPageIndex = currentPage;
                            mCurrentZoom = zoomLevel;
                        }
                        delegate.onViewportChanged(currentPage, zoomLevel);
                    });
        }

        int getCurrentPageIndex() {
            if (mCurrentPageIndex >= 0) {
                return mCurrentPageIndex;
            }
            return mPdfView != null ? mPdfView.getFirstVisiblePage() : -1;
        }

        private void clearPendingRestorePosition() {
            mSavedPageIndex = -1;
            mSavedZoom = -1f;
            mRestorePositionPending = false;
            mIsRestorePositionPosted = false;
        }

        void resetPositionState() {
            mCurrentPageIndex = -1;
            mCurrentZoom = -1f;
            clearPendingRestorePosition();
        }

        private void maybeRestorePosition() {
            // An initial #page=N navigation that has not been applied yet takes precedence over
            // restoring a previously saved scroll position. Drop the pending restore so a later
            // viewport change does not override the initial navigation once it runs.
            if (mInitialPageNumber > 0 && !mHasScrolledToInitialPage) {
                clearPendingRestorePosition();
                return;
            }
            if (mRestorePositionPending && !mIsRestorePositionPosted && mPdfView != null) {
                mIsRestorePositionPosted = true;
                final float zoom = mSavedZoom;
                final int page = mSavedPageIndex;
                final PdfView targetView = mPdfView;
                targetView.post(
                        () -> {
                            if (mPdfView != targetView || !mRestorePositionPending) {
                                return;
                            }
                            clearPendingRestorePosition();
                            if (zoom > 0) {
                                zoomTo(zoom);
                            }
                            if (page >= 0) {
                                scrollToPage(page);
                            }
                        });
            }
        }

        @VisibleForTesting
        static int calculateCurrentPage(
                PdfView pdfView, int firstVisiblePage, @Nullable SparseArray<RectF> pageLocations) {
            int currentPage = firstVisiblePage;
            if (pageLocations != null && pdfView.getHeight() > 0) {
                float threshold = pdfView.getHeight() / 2.0f;
                RectF prevRect = null;
                for (int i = 0; i < pageLocations.size(); i++) {
                    int pageIndex = pageLocations.keyAt(i);
                    RectF rect = pageLocations.valueAt(i);
                    boolean isNewRow =
                            prevRect == null
                                    || rect.left <= prevRect.left
                                    || rect.top >= prevRect.bottom;
                    if (isNewRow) {
                        if (rect.top <= threshold) {
                            currentPage = pageIndex;
                        } else {
                            break;
                        }
                    }
                    prevRect = rect;
                }
            }
            return currentPage;
        }

        /** Public no-arg constructor for FragmentManager. */
        public ChromePdfViewerFragment() {}

        public ChromePdfViewerFragment(PdfActionsDelegate handler) {
            mDelegate = handler;
        }

        public @Nullable PdfActionsDelegate getDelegate() {
            return mDelegate;
        }

        public void setDelegate(@Nullable PdfActionsDelegate delegate) {
            if (mDelegate != delegate) {
                mDelegate = delegate;
                if (mPendingSaveDelegate != delegate) {
                    mPendingSaveDelegate = null;
                }
                mDeferredSaveGeneration = NO_SAVE_GENERATION;
                mDeferredSaveDelegate = null;
                if (delegate != null) {
                    maybeSetupPdfView();
                    if (PdfUtils.isInlinePdfV2Enabled()) {
                        if (mIsEditModeFromToolbar) {
                            if (mPdfView != null) {
                                setTextSearchActive(false);
                            }
                            delegate.onEditModeChanged(true);
                        } else {
                            setToolBoxViewVisibility(delegate.shouldShowToolBoxView());
                        }
                    }
                }
            }
        }

        /** Whether the pdf has been loaded successfully. */
        @VisibleForTesting public boolean mIsLoadDocumentSuccess;

        /** Whether the pdf has emitted any load error. */
        boolean mIsLoadDocumentError;

        /** The timestamp when the pdf document starts to load. */
        long mDocumentLoadStartTimestamp;

        public void setViewTag(String tag) {
            mViewTag = tag;
        }

        public void setFilePath(@Nullable String filePath) {
            mFilePath = filePath;
        }

        public @Nullable String getFilePath() {
            return mFilePath;
        }

        public void setFileName(@Nullable String fileName) {
            mFileName = fileName;
        }

        public @Nullable String getFileName() {
            return mFileName;
        }

        public void setLoadedUrl(@Nullable String loadedUrl) {
            mLoadedUrl = loadedUrl;
        }

        public @Nullable String getLoadedUrl() {
            return mLoadedUrl;
        }

        @Override
        public void onAttach(Context context) {
            ClassLoader classLoader = ChromePdfViewerFragment.class.getClassLoader();
            Bundle arguments = getArguments();
            if (arguments != null) {
                arguments.setClassLoader(classLoader);
            }
            super.onAttach(context);
        }

        @Override
        public void onCreate(@Nullable Bundle savedInstanceState) {
            if (savedInstanceState != null) {
                savedInstanceState.setClassLoader(ChromePdfViewerFragment.class.getClassLoader());
            }
            super.onCreate(savedInstanceState);
        }

        @Override
        public void onViewCreated(View view, @Nullable Bundle savedInstanceState) {
            Bundle state = savedInstanceState;
            if (state == null) {
                state = getArguments();
            }
            if (state != null) {
                state.setClassLoader(ChromePdfViewerFragment.class.getClassLoader());
                if (state.containsKey(KEY_VIEW_TAG)) {
                    mViewTag = state.getString(KEY_VIEW_TAG, null);
                }
                mSavedPageIndex = state.getInt(KEY_SAVED_PAGE_INDEX, -1);
                mSavedZoom = state.getFloat(KEY_SAVED_ZOOM, -1f);
                mRestorePositionPending = state.getBoolean(KEY_RESTORE_POSITION_PENDING, false);
                mIsEditModeFromToolbar = state.getBoolean(KEY_IS_EDIT_MODE_FROM_TOOLBAR, false);
                if (mIsEditModeFromToolbar) {
                    mHasRecordedEditFabAction = true;
                }
                mInitialPageNumber = state.getInt(KEY_INITIAL_PAGE_NUMBER, mInitialPageNumber);
                mHasScrolledToInitialPage =
                        state.getBoolean(
                                KEY_HAS_SCROLLED_TO_INITIAL_PAGE, mHasScrolledToInitialPage);
            }
            super.onViewCreated(view, savedInstanceState);
            maybeRemoveFormEditModeListener();
            if (PdfUtils.isInlinePdfV2Enabled() && mIsEditModeFromToolbar && mDelegate != null) {
                if (mPdfView != null) {
                    setTextSearchActive(false);
                }
                mDelegate.onEditModeChanged(true);
            }
            if (getView() != null && mViewTag != null) {
                getView().setTag(mViewTag);
            }
            if (savedInstanceState != null) {
                mFilePath = savedInstanceState.getString(KEY_FILE_PATH, null);
                mFileName = savedInstanceState.getString(KEY_FILE_NAME, null);
                mLoadedUrl = savedInstanceState.getString(KEY_LOADED_URL, null);
            }
            setUpToolBoxView(view);
        }

        @Override
        public void onDestroyView() {
            super.onDestroyView();
            mIsPdfViewSetup = false;
            mIsRestorePositionPosted = false;
            if (mFirstContentLoadListener != null && mPdfView != null) {
                mPdfView.removeOnFirstContentLoadListener(mFirstContentLoadListener);
            }
            mFirstContentLoadListener = null;
            if (mPdfView != null) {
                mPdfView.setOnKeyListener(null);
            }
            mPdfView = null;
        }

        @VisibleForTesting
        void setUpToolBoxView(View view) {
            mToolBoxView = view.findViewById(R.id.toolBoxView);
            mContainerView = (ViewGroup) view;
            if (mContainerView != null && mToolBoxView != null) {
                mOriginalIndex = mContainerView.indexOfChild(mToolBoxView);
            }
            if (mToolBoxView != null) {
                overrideClickListeners(mToolBoxView);
            }
            if (PdfUtils.isInlinePdfV2Enabled()) {
                if (!PdfUtils.isInlinePdfV2EditEnabled() || mIsEditModeFromToolbar) {
                    mShowToolBoxView = false;
                } else if (mDelegate != null) {
                    mShowToolBoxView = mDelegate.shouldShowToolBoxView();
                }
                updateToolBoxView();
            }
        }

        private static final String EXTRA_PDF_FILE_NAME =
                "androidx.pdf.viewer.fragment.extra.PDF_FILE_NAME";
        private static final String EXTRA_STARTING_PAGE =
                "androidx.pdf.viewer.fragment.extra.STARTING_PAGE";

        private void openPdfInExternalEditor() {
            Context context = getContext();
            if (context == null) return;

            Uri uri = getDocumentUri();
            if (uri == null && mDelegate != null) {
                uri = mDelegate.getUri();
            }
            if (uri == null) {
                return;
            }
            if (!PdfUtils.isUriSafeForSharing(uri, context)) {
                Log.e(TAG, "Blocked openPdfInExternalEditor for unsafe URI: %s", uri);
                showCannotEditToast(context);
                return;
            }

            if (!resolveAnnotationIntent(context, uri)) {
                hideToolBox();
                showCannotEditToast(context);
                return;
            }

            Intent intent = createAnnotationIntent(uri, context);

            try {
                context.startActivity(intent);
            } catch (ActivityNotFoundException | SecurityException e) {
                Log.w(TAG, "Failed to start PDF annotator activity.", e);
                hideToolBox();
                showCannotEditToast(context);
            }
        }

        private boolean resolveAnnotationIntent(Context context, Uri uri) {
            Intent intent = createAnnotationIntent(uri, context, /* includeExtras= */ false);
            return intent.resolveActivity(context.getPackageManager()) != null;
        }

        private Intent createAnnotationIntent(Uri uri, Context context) {
            return createAnnotationIntent(uri, context, /* includeExtras= */ true);
        }

        private Intent createAnnotationIntent(Uri uri, Context context, boolean includeExtras) {
            Intent intent = new Intent(ACTION_ANNOTATE);
            intent.addCategory(Intent.CATEGORY_DEFAULT);
            intent.addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION);
            intent.setDataAndType(uri, MimeTypeUtils.PDF_MIME_TYPE);

            if (includeExtras) {
                String fileName = getFileName(uri, context.getContentResolver());
                if (fileName != null) {
                    intent.putExtra(EXTRA_PDF_FILE_NAME, fileName);
                }

                int pageNum = 0;
                if (mPdfView != null) {
                    pageNum = mPdfView.getFirstVisiblePage();
                }
                intent.putExtra(EXTRA_STARTING_PAGE, pageNum);
            }

            return intent;
        }

        private @Nullable String getFileName(Uri uri, ContentResolver contentResolver) {
            String fileName = null;
            if (ContentResolver.SCHEME_CONTENT.equals(uri.getScheme())) {
                String[] projection = new String[] {OpenableColumns.DISPLAY_NAME};
                try (Cursor cursor = contentResolver.query(uri, projection, null, null, null)) {
                    if (cursor != null && cursor.moveToFirst()) {
                        int index = cursor.getColumnIndex(OpenableColumns.DISPLAY_NAME);
                        if (index != -1) {
                            fileName = cursor.getString(index);
                        }
                    }
                } catch (SecurityException
                        | IllegalArgumentException
                        | NullPointerException
                        | IllegalStateException
                        | SQLException e) {
                    // Ignore
                }
            }
            if (fileName == null) {
                fileName = uri.getLastPathSegment();
            }
            return fileName;
        }

        private void hideToolBox() {
            if (mToolBoxView != null) {
                mToolBoxView.setVisibility(View.GONE);
            }
        }

        private void showCannotEditToast(Context context) {
            Toast.makeText(context, R.string.pdf_cannot_edit_pdf, Toast.LENGTH_SHORT).show();
        }

        public void setToolBoxViewVisibility(boolean visible) {
            if (mShowToolBoxView == visible) {
                return;
            }
            mShowToolBoxView = visible;
            updateToolBoxView();
        }

        private void updateToolBoxView() {
            if (mContainerView == null || mToolBoxView == null) {
                return;
            }
            boolean isCurrentlyAdded = mToolBoxView.getParent() != null;
            if (mShowToolBoxView && !isCurrentlyAdded) {
                int index = Math.min(mOriginalIndex, mContainerView.getChildCount());
                mContainerView.addView(mToolBoxView, index);
            } else if (!mShowToolBoxView && isCurrentlyAdded) {
                mContainerView.removeView(mToolBoxView);
            }
        }

        @Override
        public void onEnterEditMode() {
            super.onEnterEditMode();
            if (PdfUtils.isInlinePdfV2Enabled() && !mIsEditModeFromToolbar) {
                return;
            }
            if (!mHasRecordedEditFabAction) {
                PdfUtils.recordEditFabAction();
                mHasRecordedEditFabAction = true;
            }
            if (mDelegate != null) {
                if (mPdfView != null) {
                    setTextSearchActive(false);
                }
                mDelegate.onEditModeChanged(true);
            }
        }

        @Override
        public void onExitEditMode() {
            super.onExitEditMode();
            mHasRecordedEditFabAction = false;
            if (PdfUtils.isInlinePdfV2Enabled()) {
                clearInitialFormFillingStateInViewModel();
                if (!mIsEditModeFromToolbar) {
                    return;
                }
                mIsEditModeFromToolbar = false;
                setFormFillingEnabled(PdfUtils.isInlinePdfV2FormFillingEnabled());
            }
            if (mDelegate != null) {
                mDelegate.onEditModeChanged(false);
            }
        }

        private void cleanupWriteResources(
                @Nullable ParcelFileDescriptor pfd, @Nullable PdfWriteHandle handle) {
            // Can be null if we failed to open the file descriptor (e.g. invalid URI, null
            // context, or IOException during open), or if we are only cleaning up the handle.
            if (pfd != null) {
                try {
                    pfd.close();
                } catch (IOException e) {
                    Log.e(TAG, "Failed to close ParcelFileDescriptor", e);
                }
            }
            // Can be null if we are only cleaning up the pfd (e.g. in the catch block of
            // onApplyEditsSuccess to avoid double-closing the handle which is closed at the end of
            // the method).
            if (handle != null) {
                try {
                    handle.close();
                } catch (IOException e) {
                    Log.e(TAG, "Failed to close PdfWriteHandle", e);
                }
            }
        }

        @Override
        public void onApplyEditsSuccess(PdfWriteHandle handle) {
            final PdfActionsDelegate delegate = mDelegate;
            if (delegate == null) {
                clearPendingSaveTracking();
                cleanupWriteResources(null, handle);
                if (isAdded()) {
                    setEditModeEnabled(false);
                }
                return;
            }
            final int saveGeneration = consumePendingSaveGeneration(delegate);
            if (saveGeneration != delegate.getSaveGeneration()) {
                // The save was invalidated (e.g. discardChanges(), reload, destroy) while the
                // edits were being applied. Drop the result.
                cleanupWriteResources(null, handle);
                maybeRunDeferredSave();
                return;
            }
            if (getContext() == null) {
                cleanupWriteResources(null, handle);
                delegate.onPdfEditsSaveFailed(saveGeneration);
                if (isAdded()) {
                    setEditModeEnabled(false);
                }
                maybeRunDeferredSave();
                return;
            }

            ParcelFileDescriptor pfd = null;
            boolean success = false;
            boolean savedPositionForEdit = false;
            File tempFile = null;
            // TODO(crbug.com/554018452): Revisit how the fragment accesses host and PDF data.
            final boolean isIncognito = delegate.isIncognito();
            try {
                if (isIncognito) {
                    FileDescriptor fd = Os.memfd_create("annotated_pdf", 0);
                    pfd = ParcelFileDescriptor.dup(fd);
                    try {
                        Os.close(fd);
                    } catch (Exception ignored) {
                    }
                } else {
                    // Create a temporary file to write the annotated PDF to.
                    // This prevents truncating the original PDF file while the PDF library is
                    // reading
                    // from it.
                    File cacheDir = getContext().getCacheDir();
                    File pdfsDir = new File(cacheDir, "pdfs");
                    if (!pdfsDir.exists()) {
                        pdfsDir.mkdirs();
                    }
                    tempFile = File.createTempFile("annotated_", ".pdf", pdfsDir);
                    pfd =
                            ParcelFileDescriptor.open(
                                    tempFile,
                                    ParcelFileDescriptor.MODE_READ_WRITE
                                            | ParcelFileDescriptor.MODE_CREATE
                                            | ParcelFileDescriptor.MODE_TRUNCATE);
                }

                if (pfd != null) {
                    final ParcelFileDescriptor finalPfd = pfd;
                    final File finalTempFile = tempFile;
                    final AtomicBoolean handled = new AtomicBoolean(false);

                    if (mPdfView != null && !mRestorePositionPending) {
                        mSavedPageIndex = getCurrentPageIndex();
                        mSavedZoom = mPdfView.getZoom();
                        mRestorePositionPending = true;
                        savedPositionForEdit = true;
                    }
                    final boolean clearRestoreOnFailure = savedPositionForEdit;

                    Consumer<Boolean> onSaveFinished =
                            isSuccess -> {
                                if (!handled.compareAndSet(false, true)) return;
                                PostTask.postTask(
                                        TaskTraits.USER_BLOCKING_MAY_BLOCK,
                                        () -> {
                                            ParcelFileDescriptor savedPfd = null;
                                            if (isSuccess && isIncognito) {
                                                try {
                                                    savedPfd = finalPfd.dup();
                                                } catch (IOException e) {
                                                    Log.e(
                                                            TAG,
                                                            "Failed to dup ParcelFileDescriptor",
                                                            e);
                                                }
                                            }
                                            cleanupWriteResources(finalPfd, handle);
                                            boolean isCurrentSave =
                                                    mDelegate == delegate
                                                            && saveGeneration
                                                                    == delegate.getSaveGeneration();
                                            if (isSuccess
                                                    && isCurrentSave
                                                    && (isIncognito
                                                            ? (savedPfd != null)
                                                            : (finalTempFile != null
                                                                    && finalTempFile.length()
                                                                            > 0))) {
                                                final ParcelFileDescriptor finalSavedPfd = savedPfd;
                                                // Do not re-check the generation in onDone: the
                                                // delegate bumps it (resetPendingSaveState()) right
                                                // before running onDone, and only runs onDone for a
                                                // save that was verified current.
                                                delegate.onPdfEditsSaved(
                                                        finalTempFile,
                                                        finalSavedPfd,
                                                        saveGeneration,
                                                        () -> {
                                                            if (mDelegate == delegate) {
                                                                finishExitingEditMode();
                                                            }
                                                        });
                                            } else {
                                                closeQuietly(savedPfd);
                                                if (finalTempFile != null) {
                                                    finalTempFile.delete();
                                                }
                                                if (isCurrentSave) {
                                                    ThreadUtils.postOnUiThread(
                                                            () -> {
                                                                if (mDelegate == delegate
                                                                        && saveGeneration
                                                                                == delegate
                                                                                        .getSaveGeneration()) {
                                                                    delegate.onPdfEditsSaveFailed(
                                                                            saveGeneration);
                                                                    if (clearRestoreOnFailure) {
                                                                        clearPendingRestorePosition();
                                                                    }
                                                                    finishExitingEditMode();
                                                                }
                                                            });
                                                }
                                            }
                                        });
                            };

                    Continuation<Unit> continuation =
                            new Continuation<Unit>() {
                                @Override
                                public CoroutineContext getContext() {
                                    return EmptyCoroutineContext.INSTANCE;
                                }

                                @Override
                                public void resumeWith(Object result) {
                                    boolean isSuccess = result == Unit.INSTANCE;
                                    if (!isSuccess) {
                                        Log.e(TAG, "Async PDF write failed: %s", result);
                                    }
                                    onSaveFinished.accept(isSuccess);
                                }
                            };

                    Object coroutineResult = handle.writeTo(pfd, continuation);

                    if (coroutineResult != IntrinsicsKt.getCOROUTINE_SUSPENDED()) {
                        // Completed synchronously.
                        boolean isSuccess = (coroutineResult == Unit.INSTANCE);
                        onSaveFinished.accept(isSuccess);
                    }
                    success = true;
                    return;
                } else {
                    Log.e(
                            TAG,
                            "Failed to open file descriptor for writing: %s",
                            isIncognito ? "memfd" : tempFile);
                }
            } catch (Exception e) {
                Log.e(TAG, "Failed to write PDF edits", e);
            } finally {
                if (!success) {
                    cleanupWriteResources(pfd, handle);
                    if (tempFile != null) {
                        tempFile.delete();
                    }
                    if (mDelegate == delegate && saveGeneration == delegate.getSaveGeneration()) {
                        delegate.onPdfEditsSaveFailed(saveGeneration);
                        int postFailureGeneration = delegate.getSaveGeneration();
                        final boolean clearRestoreOnFailure = savedPositionForEdit;
                        ThreadUtils.postOnUiThread(
                                () -> {
                                    if (mDelegate == delegate
                                            && postFailureGeneration
                                                    == delegate.getSaveGeneration()) {
                                        if (clearRestoreOnFailure) {
                                            clearPendingRestorePosition();
                                        }
                                        finishExitingEditMode();
                                    }
                                });
                    }
                }
            }
        }

        private void finishExitingEditMode() {
            if (!isAdded()) {
                return;
            }
            enableFormFillingEditModeForResetIfNeeded();
            setEditModeEnabled(false);
        }

        @Override
        public void onApplyEditsFailed(Throwable error) {
            Log.e(TAG, "Failed to apply PDF edits", error);
            final PdfActionsDelegate delegate = mDelegate;
            if (delegate == null) {
                clearPendingSaveTracking();
                if (isAdded()) {
                    setEditModeEnabled(false);
                }
                return;
            }
            final int saveGeneration = consumePendingSaveGeneration(delegate);
            if (saveGeneration != delegate.getSaveGeneration()) {
                maybeRunDeferredSave();
                return;
            }
            delegate.onPdfEditsSaveFailed(saveGeneration);
            if (isAdded()) {
                setEditModeEnabled(false);
            }
            maybeRunDeferredSave();
        }

        void applyDraftEditsForGeneration(int saveGeneration) {
            final PdfActionsDelegate delegate = mDelegate;
            int prevGeneration = mPendingSaveGeneration;
            PdfActionsDelegate prevDelegate = mPendingSaveDelegate;
            mPendingSaveGeneration = saveGeneration;
            mPendingSaveDelegate = delegate;
            try {
                applyDraftEdits();
            } catch (ApplyInProgressException e) {
                // An invalidated save's applyDraftEdits() coroutine is still running inside
                // EditablePdfViewerFragment. Preserve its pending generation (or mark it stale if
                // untracked) so its late callback is dropped, and defer this save until the
                // in-flight apply completes.
                mPendingSaveGeneration =
                        prevGeneration == NO_SAVE_GENERATION
                                ? STALE_SAVE_GENERATION
                                : prevGeneration;
                mPendingSaveDelegate = prevDelegate;
                mDeferredSaveGeneration = saveGeneration;
                mDeferredSaveDelegate = delegate;
            } catch (IllegalStateException e) {
                mPendingSaveGeneration = prevGeneration;
                mPendingSaveDelegate = prevDelegate;
                Log.e(TAG, "Failed to start applying PDF edits", e);
                if (delegate != null && saveGeneration == delegate.getSaveGeneration()) {
                    delegate.onPdfEditsSaveFailed(saveGeneration);
                }
            }
        }

        private void maybeRunDeferredSave() {
            if (mDeferredSaveGeneration == NO_SAVE_GENERATION) {
                return;
            }
            final int deferredGeneration = mDeferredSaveGeneration;
            final PdfActionsDelegate deferredDelegate = mDeferredSaveDelegate;
            mDeferredSaveGeneration = NO_SAVE_GENERATION;
            mDeferredSaveDelegate = null;
            if (deferredDelegate == null
                    || mDelegate != deferredDelegate
                    || deferredGeneration != deferredDelegate.getSaveGeneration()) {
                return;
            }
            ThreadUtils.postOnUiThread(
                    () -> {
                        if (mDelegate == deferredDelegate
                                && deferredGeneration == deferredDelegate.getSaveGeneration()) {
                            applyDraftEditsForGeneration(deferredGeneration);
                        }
                    });
        }

        private void clearPendingSaveTracking() {
            mPendingSaveGeneration = NO_SAVE_GENERATION;
            mPendingSaveDelegate = null;
            mDeferredSaveGeneration = NO_SAVE_GENERATION;
            mDeferredSaveDelegate = null;
        }

        private int consumePendingSaveGeneration(PdfActionsDelegate delegate) {
            if (mPendingSaveGeneration == NO_SAVE_GENERATION) {
                return delegate.getSaveGeneration();
            }
            int saveGeneration = mPendingSaveGeneration;
            PdfActionsDelegate pendingDelegate = mPendingSaveDelegate;
            mPendingSaveGeneration = NO_SAVE_GENERATION;
            mPendingSaveDelegate = null;
            if (saveGeneration == STALE_SAVE_GENERATION || pendingDelegate != delegate) {
                return NO_SAVE_GENERATION;
            }
            return saveGeneration;
        }

        @Override
        public void onSaveInstanceState(Bundle outState) {
            super.onSaveInstanceState(outState);
            outState.putString(KEY_VIEW_TAG, mViewTag);
            int savedPageIndex = mSavedPageIndex;
            float savedZoom = mSavedZoom;
            boolean restorePositionPending = mRestorePositionPending;
            if (!restorePositionPending) {
                if (mPdfView != null) {
                    savedPageIndex = getCurrentPageIndex();
                    savedZoom = mPdfView.getZoom();
                    restorePositionPending = true;
                } else if (mCurrentPageIndex >= 0) {
                    savedPageIndex = mCurrentPageIndex;
                    savedZoom = mCurrentZoom;
                    restorePositionPending = true;
                }
            }
            outState.putInt(KEY_SAVED_PAGE_INDEX, savedPageIndex);
            outState.putFloat(KEY_SAVED_ZOOM, savedZoom);
            outState.putBoolean(KEY_RESTORE_POSITION_PENDING, restorePositionPending);
            outState.putBoolean(KEY_IS_EDIT_MODE_FROM_TOOLBAR, mIsEditModeFromToolbar);
            outState.putString(KEY_FILE_PATH, mFilePath);
            outState.putString(KEY_FILE_NAME, mFileName);
            outState.putString(KEY_LOADED_URL, mLoadedUrl);
            outState.putInt(KEY_INITIAL_PAGE_NUMBER, mInitialPageNumber);
            outState.putBoolean(KEY_HAS_SCROLLED_TO_INITIAL_PAGE, mHasScrolledToInitialPage);
        }

        @Override
        public boolean onLinkClicked(ExternalLink externalLink) {
            if (mDelegate != null) {
                mDelegate.onLinkClicked(externalLink.getUri());
            }
            // Always return true to consume the click event, preventing androidx.pdf from
            // falling back to its internal startActivity() call.
            return true;
        }

        private static void notifyDocumentLoaded(
                PdfActionsDelegate delegate, PdfDocument pdfDocument) {
            try {
                delegate.onDocumentLoaded(pdfDocument.getPageCount());
            } catch (PdfDocument.DocumentClosedException e) {
                Log.w(TAG, "Failed to get page count", e);
            }
        }

        @Override
        public void onLoadDocumentSuccess(PdfDocument pdfDocument) {
            super.onLoadDocumentSuccess(pdfDocument);
            scheduleInitialPageScroll();
            if (!PdfUtils.isInlinePdfV2Enabled()) {
                maybeHideToolBoxForUnsupportedEdit();
            } else {
                if (mDelegate != null) {
                    // Use the pdfDocument parameter directly rather than mPdfView.getPdfDocument(),
                    // because PdfViewerFragment attaches the document to PdfView only after
                    // onLoadDocumentSuccess() returns. Ignore callbacks whose URI does not match
                    // the currently expected document (e.g. a stale emission during fragment
                    // reuse).
                    Uri expectedUri = mDelegate.getUri();
                    Uri loadedUri = pdfDocument.getUri();
                    if (loadedUri == null || expectedUri == null || loadedUri.equals(expectedUri)) {
                        notifyDocumentLoaded(mDelegate, pdfDocument);
                    }
                }
                if (!PdfUtils.isInlinePdfV2EditEnabled()) {
                    hideToolBox();
                }
                if (mPdfView != null) {
                    mPdfView.setFormFillingEnabled(
                            PdfUtils.isInlinePdfV2FormFillingEnabled() && !mIsEditModeFromToolbar);
                }
            }

            if (mDocumentLoadStartTimestamp <= 0) {
                return;
            }
            // There should be only one success callback for each pdf. Add this confidence check to
            // be consistent with the error callback.
            if (!mIsLoadDocumentSuccess) {
                PdfUtils.recordPdfLoadTimeFirstPaired(
                        SystemClock.elapsedRealtime() - mDocumentLoadStartTimestamp);
                PdfUtils.recordPdfLoadResultDetail(PdfLoadResult.SUCCESS);
            }
            mIsLoadDocumentSuccess = true;
        }

        private void scheduleInitialPageScroll() {
            if (mHasScrolledToInitialPage || mInitialPageNumber <= 0) {
                return;
            }
            final PdfView pdfView = mPdfView;
            if (pdfView == null) {
                return;
            }
            // A navigation may already be scheduled and waiting for first content; avoid
            // registering a second listener.
            if (mFirstContentLoadListener != null) {
                return;
            }
            // scrollToPage() is 0-based and clamps out-of-range pages; mInitialPageNumber is
            // 1-based.
            final int pageIndex = mInitialPageNumber - 1;
            // The document is attached to the PdfView only after this callback returns, so
            // scrolling now would throw "Can't scrollToPage without PdfDocument". Defer the
            // navigation until the first content has loaded.
            mFirstContentLoadListener =
                    () -> {
                        scrollToPage(pageIndex);
                        // Mark the navigation as consumed only after it has actually been
                        // applied, so a config change before this point re-runs it instead of
                        // silently dropping it.
                        mHasScrolledToInitialPage = true;
                        // The listener is invoked while PdfView iterates its listener list, so
                        // remove it asynchronously to avoid a ConcurrentModificationException.
                        PdfView.OnFirstContentLoadListener listener = mFirstContentLoadListener;
                        if (listener != null) {
                            pdfView.post(() -> pdfView.removeOnFirstContentLoadListener(listener));
                        }
                        // Clear the field so the lambda and its captured references (this,
                        // pdfView) are eligible for garbage collection once it has run.
                        mFirstContentLoadListener = null;
                    };
            pdfView.addOnFirstContentLoadListener(mFirstContentLoadListener);
        }

        private void maybeHideToolBoxForUnsupportedEdit() {
            Context context = getContext();
            if (context == null) return;

            Uri uri = getDocumentUri();
            if (uri == null && mDelegate != null) {
                uri = mDelegate.getUri();
            }
            if (uri == null) {
                return;
            }
            if (!PdfUtils.isUriSafeForSharing(uri, context)
                    || !resolveAnnotationIntent(context, uri)) {
                hideToolBox();
            }
        }

        @Override
        public void onLoadDocumentError(Throwable throwable) {
            if (mDocumentLoadStartTimestamp <= 0) {
                return;
            }
            // Only record the first error emitted.
            if (!mIsLoadDocumentError) {
                PdfUtils.recordPdfLoadResultDetail(PdfLoadResult.ERROR);
            }
            mIsLoadDocumentError = true;
            if (mDelegate != null) {
                mDelegate.onDocumentLoadFailed();
            }
        }

        @VisibleForTesting
        static int getSafePageIndex(int pageIndex, int pageCount) {
            return pageCount > 0
                    ? Math.min(Math.max(0, pageIndex), pageCount - 1)
                    : Math.max(0, pageIndex);
        }

        void scrollToPage(int pageIndex) {
            PdfView pdfView = mPdfView;
            if (pdfView == null) {
                return;
            }
            PdfDocument pdfDocument = pdfView.getPdfDocument();
            if (pdfDocument == null) {
                return;
            }
            int pageCount;
            try {
                pageCount = pdfDocument.getPageCount();
            } catch (PdfDocument.DocumentClosedException e) {
                Log.w(TAG, "Failed to get page count for scroll", e);
                return;
            }
            if (pageCount <= 0) {
                return;
            }
            int safePageIndex = getSafePageIndex(pageIndex, pageCount);
            // 1. Get the current height of the view in pixels.
            float viewHeightPx = pdfView.getHeight();

            // 2. Get the current zoom level.
            float currentZoom = pdfView.getZoom();

            // 3. Calculate half of the viewport height in PDF content units (points).
            // Formula: (Pixels / 2) / Zoom = Content Points
            // When the viewer "centers" this point, the top of the page (0,0)
            // will be pushed exactly to the top of the screen.
            float yOffsetPoints = (viewHeightPx / 2f) / currentZoom;

            // 4. Use the single-argument scrollToPosition.
            // The internal logic will center this offset, resulting in a top-aligned page.
            pdfView.scrollToPosition(new PdfPoint(safePageIndex, 0f, yOffsetPoints));
        }

        void setDefaultZoom(int pageIndex, @Nullable Consumer<Float> onComplete) {
            PdfView pdfView = mPdfView;
            if (pdfView == null) {
                if (onComplete != null) {
                    PostTask.postTask(TaskTraits.UI_DEFAULT, () -> onComplete.accept(1.0f));
                }
                return;
            }

            // 1. Get the viewport width in actual screen pixels
            int viewportWidthPx =
                    pdfView.getWidth() - pdfView.getPaddingLeft() - pdfView.getPaddingRight();

            // 2. Convert screen pixels directly to DP using Android's density
            float density = pdfView.getContext().getResources().getDisplayMetrics().density;
            float viewportWidthDp = viewportWidthPx / density;

            runWithPageInfo(
                    pageIndex,
                    pageInfo -> {
                        if (pageInfo == null) {
                            if (onComplete != null) {
                                PostTask.postTask(
                                        TaskTraits.UI_DEFAULT, () -> onComplete.accept(1.0f));
                            }
                            return;
                        }
                        float newZoom =
                                calculateUnclampedFitToPageZoom(
                                        pageInfo,
                                        /* fitToPage= */ false,
                                        pdfView,
                                        /* zoomRatio= */ viewportWidthDp >= 600 ? 0.5f : 1.0f);
                        PostTask.postTask(
                                TaskTraits.UI_DEFAULT,
                                () -> {
                                    if (newZoom > 0f) {
                                        setPdfViewMinZoom(
                                                pdfView,
                                                newZoom * PdfToolbarCoordinator.MIN_DISPLAY_ZOOM);
                                        setPdfViewMaxZoom(
                                                pdfView,
                                                newZoom * PdfToolbarCoordinator.MAX_DISPLAY_ZOOM);
                                    }
                                    float zoomToReport = newZoom;
                                    if (!mRestorePositionPending) {
                                        pdfView.setZoom(newZoom);
                                    } else {
                                        zoomToReport = pdfView.getZoom();
                                    }
                                    pdfView.setHorizontalPageSpacing(2);
                                    pdfView.setVerticalPageSpacing(2);
                                    if (onComplete != null) {
                                        onComplete.accept(zoomToReport);
                                    }
                                });
                    });
        }

        private static void setPdfViewMinZoom(PdfView pdfView, float minZoom) {
            if (minZoom <= 0f) return;
            pdfView.setMinZoom(minZoom);
            // PdfView#setMinZoom clamps to PdfView.MIN_PERMISSIBLE_ZOOM (0.5f), which prevents
            // zooming out to 25% display zoom whenever the 100% baseline zoom is below 2.0f.
            if (minZoom < PdfView.MIN_PERMISSIBLE_ZOOM) {
                try {
                    if (sPdfViewMinZoomField == null) {
                        Field minZoomField = PdfView.class.getDeclaredField("minZoom");
                        minZoomField.setAccessible(true);
                        sPdfViewMinZoomField = minZoomField;
                    }
                    sPdfViewMinZoomField.setFloat(pdfView, minZoom);
                } catch (ReflectiveOperationException e) {
                    Log.w(TAG, "Failed to set PdfView minZoom below MIN_PERMISSIBLE_ZOOM", e);
                }
            }
        }

        private static void setPdfViewMaxZoom(PdfView pdfView, float maxZoom) {
            if (maxZoom <= 0f) return;
            pdfView.setMaxZoom(maxZoom);
            // PdfView#setMaxZoom clamps to PdfView.MAX_PERMISSIBLE_ZOOM (25.0f), which prevents
            // zooming in to 500% display zoom whenever the 100% baseline zoom exceeds 5.0f.
            if (maxZoom > PdfView.MAX_PERMISSIBLE_ZOOM) {
                try {
                    if (sPdfViewMaxZoomField == null) {
                        Field maxZoomField = PdfView.class.getDeclaredField("maxZoom");
                        maxZoomField.setAccessible(true);
                        sPdfViewMaxZoomField = maxZoomField;
                    }
                    sPdfViewMaxZoomField.setFloat(pdfView, maxZoom);
                } catch (ReflectiveOperationException e) {
                    Log.w(TAG, "Failed to set PdfView maxZoom above MAX_PERMISSIBLE_ZOOM", e);
                }
            }
        }

        void setPagesPerRow(boolean twoPagesPerRowEnabled) {
            mTwoPagesPerRowEnabled = twoPagesPerRowEnabled;
            if (mPdfView != null) {
                mPdfView.setPagesPerRow(twoPagesPerRowEnabled ? 2 : 1);
            }
        }

        void zoomTo(float zoomLevel) {
            if (mPdfView != null) {
                mPdfView.setZoom(zoomLevel);
            }
        }

        // TODO(crbug.com/588470531): Replace PdfSearchView button-click workaround once
        // PdfViewerFragment exposes public find-next/previous APIs.
        void findNextMatch(boolean forward) {
            PdfSearchView searchView = getPdfSearchView();
            EditText queryBox = searchView.getSearchQueryBox();
            if (TextUtils.isEmpty(queryBox.getText())) {
                queryBox.requestFocus();
                return;
            }
            ImageButton button =
                    forward ? searchView.getFindNextButton() : searchView.getFindPrevButton();
            if (button.isEnabled()) {
                if (mPdfView != null) {
                    mPdfView.requestFocus();
                }
                button.performClick();
            }
        }

        @VisibleForTesting
        float calculateFitToPageZoom(
                PageInfo info, boolean fitToPage, PdfView pdfView, float zoomRatio) {
            float newZoom = calculateUnclampedFitToPageZoom(info, fitToPage, pdfView, zoomRatio);
            if (newZoom <= 0f) return 0f;
            return Math.max(pdfView.getMinZoom(), Math.min(newZoom, pdfView.getMaxZoom()));
        }

        private float calculateUnclampedFitToPageZoom(
                PageInfo info, boolean fitToPage, PdfView pdfView, float zoomRatio) {
            int contentWidth = info.getWidth();
            int contentHeight = info.getHeight();
            if (contentWidth <= 0 || (fitToPage && contentHeight <= 0)) return 0f;

            int viewportWidth =
                    pdfView.getWidth() - pdfView.getPaddingLeft() - pdfView.getPaddingRight();
            if (viewportWidth <= 0) return 0f;

            int pagesPerRow = mTwoPagesPerRowEnabled ? 2 : 1;
            int totalContentWidth = contentWidth * pagesPerRow;
            float zoomWidth = ((float) viewportWidth * zoomRatio) / totalContentWidth;
            float newZoom = zoomWidth;

            if (fitToPage) {
                int viewportHeight =
                        pdfView.getHeight() - pdfView.getPaddingTop() - pdfView.getPaddingBottom();
                if (viewportHeight <= 0) return 0f;
                float zoomHeight = ((float) viewportHeight * zoomRatio) / contentHeight;
                newZoom = Math.min(zoomWidth, zoomHeight);
            }

            return newZoom;
        }

        private void runWithPageInfo(int pageIndex, Consumer<@Nullable PageInfo> action) {
            PdfView pdfView = mPdfView;
            if (pdfView == null) {
                action.accept(null);
                return;
            }

            // pdfDocument can legitimately be null during tab teardown or concurrent switches.
            PdfDocument pdfDocument = pdfView.getPdfDocument();
            if (pdfDocument == null) {
                action.accept(null);
                return;
            }

            int pageCount;
            try {
                pageCount = pdfDocument.getPageCount();
            } catch (PdfDocument.DocumentClosedException e) {
                Log.w(TAG, "Failed to get page count for page info", e);
                action.accept(null);
                return;
            }
            if (pageCount <= 0) {
                action.accept(null);
                return;
            }
            int safePageIndex = getSafePageIndex(pageIndex, pageCount);

            try {
                pdfDocument.getPageInfo(
                        safePageIndex,
                        new Continuation<PageInfo>() {
                            @Override
                            public CoroutineContext getContext() {
                                return EmptyCoroutineContext.INSTANCE;
                            }

                            @Override
                            public void resumeWith(Object result) {
                                if (result instanceof PageInfo pageInfo) {
                                    action.accept(pageInfo);
                                } else {
                                    Log.w(TAG, "Failed to get page info. Result: %s", result);
                                    action.accept(null);
                                }
                            }
                        });
            } catch (PdfDocument.DocumentClosedException e) {
                Log.w(TAG, "Failed to get page info", e);
                action.accept(null);
            }
        }

        void fitToPage(boolean fitToPage, int pageIndex) {
            fitToPage(fitToPage, pageIndex, null);
        }

        void fitToPage(boolean fitToPage, int pageIndex, @Nullable Consumer<Float> onComplete) {
            PdfView pdfView = mPdfView;
            if (pdfView == null) {
                if (onComplete != null) {
                    PostTask.postTask(TaskTraits.UI_DEFAULT, () -> onComplete.accept(-1f));
                }
                return;
            }

            runWithPageInfo(
                    pageIndex,
                    pageInfo -> {
                        if (pageInfo == null) {
                            if (onComplete != null) {
                                PostTask.postTask(
                                        TaskTraits.UI_DEFAULT, () -> onComplete.accept(-1f));
                            }
                            return;
                        }
                        float newZoom =
                                calculateFitToPageZoom(
                                        pageInfo, fitToPage, pdfView, /* zoomRatio= */ 1.0f);
                        PostTask.postTask(
                                TaskTraits.UI_DEFAULT,
                                () -> {
                                    if (onComplete != null) {
                                        onComplete.accept(newZoom);
                                    }
                                    pdfView.setZoom(newZoom);
                                    // Scroll to the top of the page after zooming.
                                    scrollToPage(pageIndex);
                                });
                    });
        }

        @Override
        public void onResume() {
            super.onResume();
            if (mToolBoxView != null) {
                overrideClickListeners(mToolBoxView);
            }
        }

        private void overrideClickListeners(View view) {
            view.setOnClickListener(
                    v -> {
                        if (PdfUtils.isInlinePdfV2Enabled()) {
                            if (mDelegate != null) {
                                mDelegate.enterEditMode();
                            }
                        } else {
                            PdfUtils.recordEditFabAction();
                            openPdfInExternalEditor();
                        }
                    });
            if (view instanceof ViewGroup group) {
                for (int i = 0; i < group.getChildCount(); i++) {
                    overrideClickListeners(group.getChildAt(i));
                }
            }
        }
    }

    /** Returns the intended view for PdfPage tab. */
    @Override
    @VisibleForTesting(otherwise = VisibleForTesting.PACKAGE_PRIVATE)
    public View getView() {
        return mView;
    }

    /**
     * Show pdf specific find in page UI.
     *
     * @return whether the pdf specific find in page UI is shown.
     */
    @Override
    public boolean findInPage() {
        if (mChromePdfViewerFragment != null
                && mChromePdfViewerFragment.isAdded()
                && mChromePdfViewerFragment.mPdfView != null
                && mChromePdfViewerFragment.mIsLoadDocumentSuccess) {
            if (isEditModeActive()) {
                if (hasUnsavedChanges()) {
                    showFindInPageDisabledToast();
                    return false;
                }
                exitEditMode();
            }
            mChromePdfViewerFragment.setTextSearchActive(true);
            PdfUtils.recordFindInPage(mFindInPageCount++);
            return true;
        }
        return false;
    }

    @Override
    public boolean findNext(boolean forward) {
        if (mChromePdfViewerFragment == null
                || !mChromePdfViewerFragment.isAdded()
                || mChromePdfViewerFragment.mPdfView == null
                || !mChromePdfViewerFragment.mIsLoadDocumentSuccess) {
            return false;
        }
        if (isEditModeActive() || !mChromePdfViewerFragment.isTextSearchActive()) {
            return findInPage();
        }
        mChromePdfViewerFragment.findNextMatch(forward);
        return true;
    }

    @VisibleForTesting
    void showFindInPageDisabledToast() {
        Toast.makeText(
                        mActivity,
                        R.string.pdf_find_in_page_disabled_unsaved_changes,
                        Toast.LENGTH_SHORT)
                .show();
    }

    /**
     * Called after a pdf page has been removed from the view hierarchy and will no longer be used.
     */
    @Override
    @SuppressWarnings({"NullAway"})
    public void destroy() {
        mIsDestroyed = true;
        resetPendingSaveState();
        if (mPdfSandboxHandle != null) {
            mPdfSandboxHandle.close();
            mPdfSandboxHandle = null;
        }
        if (mTab != null && !mTab.isDestroyed()) {
            try {
                if (mTab.getUserDataHost().getUserData(BeforeUnloadCallback.class)
                        == mBeforeUnloadCallback) {
                    mTab.getUserDataHost().removeUserData(BeforeUnloadCallback.class);
                }
            } catch (IllegalStateException ignored) {
                // UserDataHost was already destroyed or key was already removed.
            }
        }
        if (mToolbarCoordinator != null) {
            mToolbarCoordinator.destroy();
        }
        if (mModalDialogModel != null && mActivity instanceof ModalDialogManagerHolder holder) {
            ModalDialogManager modalDialogManager = holder.getModalDialogManager();
            if (modalDialogManager != null) {
                modalDialogManager.dismissDialog(
                        mModalDialogModel, DialogDismissalCause.ACTIVITY_DESTROYED);
            }
            mModalDialogModel = null;
        }
        if (mAlertDialog != null) {
            mAlertDialogCancelRunnable = null;
            mAlertDialog.dismiss();
            mAlertDialog = null;
        }
        if (mChromePdfViewerFragment == null) {
            return;
        }
        mPdfFragmentViewTracker.removeViewWithTag(mTabId);

        // Record abort when there is paired pdf load but no load success or error.
        recordAbortIfLoadInProgress();
        if (mChromePdfViewerFragment.getDelegate() == this) {
            mChromePdfViewerFragment.setDelegate(null);
            if (!mFragmentManager.isDestroyed()) {
                FragmentTransaction transaction =
                        mFragmentManager.beginTransaction().remove(mChromePdfViewerFragment);
                if (PdfUtils.isReuseFragmentEnabled()) {
                    transaction.commitNowAllowingStateLoss();
                } else {
                    transaction.commitAllowingStateLoss();
                }
            }
        }
        mChromePdfViewerFragment = null;
    }

    /**
     * Called after pdf download complete.
     *
     * @param pdfFilePath The filepath of the downloaded pdf document.
     * @param pdfFileName The filename of the downloaded pdf document.
     */
    @Override
    public void onDownloadComplete(String pdfFilePath, String pdfFileName) {
        resetPendingSaveState();
        mTitle = pdfFileName;
        String oldFilePath = mPdfFilePath;
        String oldLoadedUrl = mLoadedUrl;
        Uri oldUri = mUri;
        if (oldFilePath != null && !oldFilePath.equals(pdfFilePath)) {
            if (mIsIncognito && oldUri != null) {
                PdfContentProvider.removeContentUri(oldUri.toString());
            }
            PdfUtils.maybeDeleteTransientFile(oldFilePath, oldLoadedUrl);
        }
        mLoadedUrl = mUrl;
        // mIsPdfLoaded is true if a PDF document is already loaded (e.g. on reload or redownload).
        // When fragment reuse is enabled, reset the load state and load the document into the
        // existing fragment. Otherwise, reload the fragment with the new file path.
        if (mIsPdfLoaded) {
            if (PdfUtils.isReuseFragmentEnabled()) {
                resetLoadState();
                loadPdfFile(pdfFilePath);
            } else {
                mPdfFilePath = pdfFilePath;
                mUri = PdfUtils.getContentUri(mPdfFilePath, mTitle, mTabId, mIsIncognito);
                reload();
            }
        } else {
            loadPdfFile(pdfFilePath);
        }
    }

    @Override
    public void onDownloadFailed() {
        mProgressBar.setVisibility(View.GONE);
        Toast.makeText(mView.getContext(), R.string.pdf_download_failed, Toast.LENGTH_SHORT).show();
    }

    /** Returns the filepath of the pdf document. */
    @Nullable
    @Override
    public String getFilepath() {
        if (mLoadedUrl == null || !PdfUtils.isPdfUrlMatch(mLoadedUrl, mUrl)) {
            return null;
        }
        return mPdfFilePath;
    }

    /**
     * Updates the PDF file path and URI after changes are saved.
     *
     * <p>Note: {@link #mLoadedUrl} is intentionally retained to preserve the download origin URL so
     * that transient file cleanup continues to operate correctly if a subsequent redownload/reload
     * occurs.
     *
     * @param tempFile The temporary file containing the saved PDF content (non-Incognito).
     * @param pfd The ParcelFileDescriptor containing the saved PDF content in memory (Incognito).
     *     In Incognito, ownership passes to {@link PdfContentProvider}.
     * @param saveGeneration The save generation the edits were applied for. If it is no longer
     *     current by the time the result would be applied, the result is dropped and its outputs
     *     cleaned up.
     * @param onDone The callback to execute when the update has completed.
     */
    private void updatePdfAfterSave(
            @Nullable File tempFile,
            @Nullable ParcelFileDescriptor pfd,
            int saveGeneration,
            Runnable onDone) {
        if (mIsIncognito) {
            ParcelFileDescriptor savedPfd = pfd;
            if (savedPfd == null && tempFile != null) {
                try {
                    // In incognito, adopt the new temporary file descriptor into the
                    // PdfContentProvider so that it matches the secure sharing design.
                    savedPfd =
                            ParcelFileDescriptor.open(
                                    tempFile, ParcelFileDescriptor.MODE_READ_ONLY);
                } catch (IOException e) {
                    Log.e(TAG, "Failed to open temporary PDF file descriptor", e);
                } finally {
                    // Delete temp file from disk immediately to ensure incognito privacy and avoid
                    // disk leaks.
                    if (tempFile.exists()) {
                        tempFile.delete();
                    }
                }
            }
            if (!isCurrentSaveGeneration(saveGeneration)) {
                closeQuietly(savedPfd);
                return;
            }

            final ParcelFileDescriptor finalPfd = savedPfd;
            ThreadUtils.postOnUiThread(
                    () -> {
                        if (!isCurrentSaveGeneration(saveGeneration)) {
                            closeQuietly(finalPfd);
                            return;
                        }
                        Uri oldUri = null;
                        boolean uriUpdated = false;
                        if (finalPfd != null) {
                            // Give the descriptor itself to PdfContentProvider, which takes
                            // ownership of it. Do not register a "/proc/self/fd/N" path: N only
                            // names a descriptor number, which the process can reuse for an
                            // unrelated file after N is closed.
                            Uri newUri =
                                    PdfContentProvider.createContentUri(
                                            mTabId, /* filePath= */ null, finalPfd, mTitle);
                            if (newUri != null) {
                                oldUri = mUri;
                                mPdfFilePath = newUri.toString();
                                mUri = newUri;
                                uriUpdated = true;
                            } else {
                                closeQuietly(finalPfd);
                            }
                        }
                        if (!uriUpdated) {
                            onPdfEditsSaveFailed(saveGeneration);
                            if (mChromePdfViewerFragment != null
                                    && mChromePdfViewerFragment.getDelegate() == this) {
                                mChromePdfViewerFragment.clearPendingRestorePosition();
                                mChromePdfViewerFragment.finishExitingEditMode();
                            }
                            return;
                        }
                        applySavedPdfToFragment(/* shouldUpdate= */ true, onDone);
                        if (oldUri != null && !oldUri.equals(mUri)) {
                            PdfContentProvider.removeContentUri(oldUri.toString());
                        }
                    });
        } else {
            if (tempFile == null) {
                closeQuietly(pfd);
                ThreadUtils.postOnUiThread(
                        () -> {
                            if (!isCurrentSaveGeneration(saveGeneration)) {
                                return;
                            }
                            onDone.run();
                        });
                return;
            }
            // Volatile read: pairs with UI-thread writes to mPdfFilePath (e.g. in onUrlChanged()
            // and onDownloadComplete()) ordered after resetPendingSaveState() increments
            // mSaveGeneration, so observing a new path guarantees observing the new generation.
            String targetFilePath = mPdfFilePath;
            if (!isCurrentSaveGeneration(saveGeneration)) {
                cleanupStaleSaveOutputs(tempFile, pfd);
                return;
            }
            boolean overwritten = false;
            String updatedFilePath = null;
            if (targetFilePath != null) {
                Uri uri = Uri.parse(targetFilePath);
                String scheme = uri.getScheme();
                if (UrlConstants.FILE_SCHEME.equals(scheme)) {
                    String path = uri.getPath();
                    if (path != null) {
                        File originalFile = new File(path);
                        overwritten = overwriteOriginalFile(tempFile, originalFile, saveGeneration);
                        if (overwritten) {
                            updatedFilePath = Uri.fromFile(originalFile).toString();
                        }
                    }
                } else if (UrlConstants.CONTENT_SCHEME.equals(scheme)) {
                    overwritten = overwriteOriginalContentUri(tempFile, uri, saveGeneration);
                    if (overwritten) {
                        updatedFilePath = targetFilePath;
                    }
                } else {
                    File originalFile = new File(targetFilePath);
                    overwritten = overwriteOriginalFile(tempFile, originalFile, saveGeneration);
                    if (overwritten) {
                        updatedFilePath = originalFile.getAbsolutePath();
                    }
                }
            }

            if (!isCurrentSaveGeneration(saveGeneration)) {
                cleanupStaleSaveOutputs(tempFile, pfd);
                return;
            }

            if (overwritten) {
                if (tempFile.exists()) {
                    tempFile.delete();
                }
            } else {
                updatedFilePath = tempFile.getAbsolutePath();
            }

            final String finalUpdatedFilePath = updatedFilePath;
            final boolean finalOverwritten = overwritten;
            ThreadUtils.postOnUiThread(
                    () -> {
                        if (!isCurrentSaveGeneration(saveGeneration)) {
                            if (!finalOverwritten) {
                                PostTask.postTask(
                                        TaskTraits.BEST_EFFORT_MAY_BLOCK,
                                        () -> cleanupStaleSaveOutputs(tempFile, /* pfd= */ null));
                            }
                            return;
                        }
                        if (finalUpdatedFilePath != null) {
                            mPdfFilePath = finalUpdatedFilePath;
                            mUri = PdfUtils.getUriFromFilePath(mPdfFilePath);
                            // mLoadedUrl is intentionally retained to preserve download origin
                            // for transient file cleanup on reload.
                        }
                        applySavedPdfToFragment(finalUpdatedFilePath != null, onDone);
                    });
        }
    }

    private void applySavedPdfToFragment(boolean shouldUpdate, Runnable onDone) {
        if (shouldUpdate && mChromePdfViewerFragment != null) {
            mChromePdfViewerFragment.setFilePath(mPdfFilePath);
            mChromePdfViewerFragment.setFileName(mTitle);
            mChromePdfViewerFragment.setLoadedUrl(mLoadedUrl);
        }
        // finishExitingEditMode() must be called via onDone before updating the
        // fragment's document URI. Otherwise:
        // 1. In form filling, setDocumentUri() clears editablePdfDocument before
        //    finishExitingEditMode() runs, preventing hasUnsavedChanges() from
        //    detecting changes and failing to clear SavedStateHandle["formEditInfos"].
        // 2. In toolbar editing, EditableDocumentViewModel.resetState() sets
        //    PdfEditMode.Disabled before resetting didApplyEdits to false, which
        //    triggers a duplicate concurrent forceLoadDocument() alongside
        //    loadDocument().
        onDone.run();
        // Same-URI local overwrites skip setDocumentUri() and rely on onDone
        // (finishExitingEditMode()) to reload the updated document from disk.
        if (shouldUpdate
                && mChromePdfViewerFragment != null
                && mUri != null
                && !mUri.equals(mChromePdfViewerFragment.getDocumentUri())) {
            mChromePdfViewerFragment.setDocumentUri(mUri);
        }
    }

    // Re-check saveGeneration immediately before each destructive I/O step without holding a
    // lock shared with UI-thread invalidation (blocking the UI thread on disk or ContentProvider
    // I/O risks ANRs/deadlocks, and aborting mid-copy after truncation would corrupt the PDF).
    @VisibleForTesting
    boolean overwriteOriginalFile(File tempFile, File originalFile, int saveGeneration) {
        if (!isCurrentSaveGeneration(saveGeneration)) {
            return false;
        }
        try {
            if (tempFile.renameTo(originalFile)) {
                return true;
            }
            if (!isCurrentSaveGeneration(saveGeneration)) {
                return false;
            }
            try (FileInputStream is = new FileInputStream(tempFile);
                    FileOutputStream os = new FileOutputStream(originalFile)) {
                FileUtils.copyStream(is, os);
                return true;
            }
        } catch (IOException | SecurityException e) {
            Log.e(TAG, "No write permission for original file path: %s", originalFile.getPath(), e);
            return false;
        }
    }

    @VisibleForTesting
    boolean overwriteOriginalContentUri(File tempFile, Uri uri, int saveGeneration) {
        if (mActivity == null || !isCurrentSaveGeneration(saveGeneration)) {
            return false;
        }
        try (FileInputStream is = new FileInputStream(tempFile);
                OutputStream os = mActivity.getContentResolver().openOutputStream(uri, "wt")) {
            if (os != null) {
                FileUtils.copyStream(is, os);
                return true;
            } else {
                return false;
            }
        } catch (SecurityException | IllegalArgumentException | UnsupportedOperationException e) {
            Log.e(TAG, "No write permission for original URI", e);
            return false;
        } catch (IOException e) {
            Log.e(TAG, "IO exception when writing to original URI", e);
            return false;
        }
    }

    private static boolean isUsableRestoredFilePath(@Nullable String restoredFilePath) {
        if (restoredFilePath == null) {
            return false;
        }
        Uri uri = Uri.parse(restoredFilePath);
        String scheme = uri.getScheme();
        if (UrlConstants.CONTENT_SCHEME.equals(scheme)) {
            return true;
        }
        String path = UrlConstants.FILE_SCHEME.equals(scheme) ? uri.getPath() : restoredFilePath;
        return path != null && new File(path).exists();
    }

    private void loadPdfFile(@Nullable String pdfFilePath) {
        mPdfFilePath = pdfFilePath;
        mHasPendingLoad = pdfFilePath != null && !mIsPdfLoaded;
        loadPdfFile();
    }

    @Override
    public void resetLoadState() {
        mIsPdfLoaded = false;
        mHasPendingLoad = false;
        mIsFragmentRestored = false;
        mIsFitToPageActive = TriState.NOT_SET;
        mLastFitZoom = -1f;
        if (mChromePdfViewerFragment != null) {
            // Pair any superseded in-flight load with ABORT before resetting tracking fields so
            // subsequent loads on the reused fragment record their own paired result metrics and
            // stale callbacks fired while resetting are ignored.
            recordAbortIfLoadInProgress();
            mChromePdfViewerFragment.mDocumentLoadStartTimestamp = 0;
            mChromePdfViewerFragment.mIsLoadDocumentSuccess = false;
            mChromePdfViewerFragment.mIsLoadDocumentError = false;
            if (mChromePdfViewerFragment.isAdded()) {
                mChromePdfViewerFragment.setEditModeEnabled(false);
                mChromePdfViewerFragment.setDocumentUri(null);
            }
            mChromePdfViewerFragment.setIsEditModeFromToolbar(false);
            mChromePdfViewerFragment.clearInitialFormFillingStateInViewModel();
            mChromePdfViewerFragment.setPagesPerRow(false);
            mChromePdfViewerFragment.resetPositionState();
        }
        // Reset two-pages-per-row state early so the overflow menu doesn't show a stale label while
        // loading, and to prevent permanent out-of-sync state if loading fails or is aborted before
        // onDocumentLoaded() is invoked.
        mHasMadeAnyChanges = false;
        mIsEditModeActive = false;
        if (mToolbarCoordinator != null) {
            mToolbarCoordinator.resetTwoPagesPerRow();
            mToolbarCoordinator.setEditModeActive(false);
        }
        resetPendingSaveState();
        updateToolBoxViewVisibility();
    }

    private void recordAbortIfLoadInProgress() {
        if (mChromePdfViewerFragment != null
                && mChromePdfViewerFragment.mDocumentLoadStartTimestamp > 0
                && !mChromePdfViewerFragment.mIsLoadDocumentSuccess
                && !mChromePdfViewerFragment.mIsLoadDocumentError) {
            PdfUtils.recordPdfLoadResultDetail(PdfLoadResult.ABORT);
        }
    }

    @Override
    public void discardChanges() {
        if (mChromePdfViewerFragment != null) {
            if (mChromePdfViewerFragment.isAdded()) {
                mChromePdfViewerFragment.enableFormFillingEditModeForResetIfNeeded();
                mChromePdfViewerFragment.setEditModeEnabled(false);
            }
            mChromePdfViewerFragment.setIsEditModeFromToolbar(false);
            if (PdfUtils.isInlinePdfV2Enabled()) {
                mChromePdfViewerFragment.clearInitialFormFillingStateInViewModel();
                mChromePdfViewerFragment.setFormFillingEnabled(
                        PdfUtils.isInlinePdfV2FormFillingEnabled());
            }
        }
        // Override any synchronous side-effects from setEditModeEnabled(false).
        mHasMadeAnyChanges = false;
        mIsEditModeActive = false;
        if (mToolbarCoordinator != null) {
            mToolbarCoordinator.setEditModeActive(false);
        }
        resetPendingSaveState();
        updateToolBoxViewVisibility();

        for (Observer observer : mObservers) {
            // Observers will now correctly read hasChanges() as false.
            observer.onHasChangesChanged();
        }
    }

    private void loadPdfFile() {
        if (mIsPdfLoaded) {
            return;
        }
        if (mPdfFilePath == null) {
            return;
        }
        if (mView.getParent() == null) {
            return;
        }
        mUri = PdfUtils.getContentUri(mPdfFilePath, mTitle, mTabId, mIsIncognito);
        PdfUtils.recordIsUriNull(mUri == null);
        loadPdfInternal();
    }

    @Override
    public void reload() {
        if (mUri == null) {
            return;
        }
        // Reset two-pages-per-row state early so the overflow menu doesn't show a stale label while
        // reloading, and to prevent permanent out-of-sync state if the reload fails or is aborted
        // before onDocumentLoaded() is invoked.
        if (mToolbarCoordinator != null) {
            mToolbarCoordinator.resetTwoPagesPerRow();
        }

        if (hasChanges()) {
            showReloadConfirmationDialog(this::performReload);
        } else {
            performReload();
        }
    }

    @Override
    public boolean hasChanges() {
        if (mHasMadeAnyChanges) {
            return true;
        }
        if (mChromePdfViewerFragment != null && mChromePdfViewerFragment.isAdded()) {
            try {
                return mChromePdfViewerFragment.hasUnsavedChanges();
            } catch (IllegalStateException e) {
                return false;
            }
        }
        return false;
    }

    @Override
    public void showReloadConfirmationDialog(Runnable onConfirm) {
        if (mActivity == null || mActivity.isFinishing() || mActivity.isDestroyed()) {
            return;
        }
        ModalDialogManager modalDialogManager = null;
        Runnable onConfirmWithMetric =
                () -> {
                    PdfUtils.recordDiscardAnnotations();
                    discardChanges();
                    if (onConfirm != null) {
                        onConfirm.run();
                    }
                };
        if (mActivity instanceof ModalDialogManagerHolder holder) {
            modalDialogManager = holder.getModalDialogManager();
        }
        if (modalDialogManager != null) {
            showUnsavedChangesModalDialog(
                    modalDialogManager,
                    R.string.pdf_unsaved_changes_dialog_reload_title,
                    R.string.pdf_unsaved_changes_dialog_reload_button,
                    onConfirmWithMetric,
                    /* onCancel= */ null);
        } else {
            showUnsavedChangesAlertDialog(
                    R.string.pdf_unsaved_changes_dialog_reload_title,
                    R.string.pdf_unsaved_changes_dialog_reload_button,
                    onConfirmWithMetric,
                    /* onCancel= */ null);
        }
    }

    private void performReload() {
        int page = -1;
        float zoom = -1f;
        boolean pending = false;
        if (mChromePdfViewerFragment != null) {
            if (mChromePdfViewerFragment.mRestorePositionPending) {
                page = mChromePdfViewerFragment.mSavedPageIndex;
                zoom = mChromePdfViewerFragment.mSavedZoom;
                pending = true;
            } else if (mChromePdfViewerFragment.mPdfView != null) {
                page = mChromePdfViewerFragment.getCurrentPageIndex();
                zoom = mChromePdfViewerFragment.mPdfView.getZoom();
                pending = true;
            }
        }

        mIsPdfLoaded = false;
        resetPendingSaveState();
        // Remove current fragment.
        if (mChromePdfViewerFragment != null) {
            if (mChromePdfViewerFragment.getDelegate() == this) {
                mChromePdfViewerFragment.setDelegate(null);
            }
            mFragmentManager
                    .beginTransaction()
                    .remove(mChromePdfViewerFragment)
                    .commitAllowingStateLoss();
            mFragmentManager.executePendingTransactions();
        }

        // Create new fragment.
        mChromePdfViewerFragment = new ChromePdfViewerFragment(this);

        Bundle args = new Bundle();
        args.putInt(ChromePdfViewerFragment.KEY_SAVED_PAGE_INDEX, page);
        args.putFloat(ChromePdfViewerFragment.KEY_SAVED_ZOOM, zoom);
        args.putBoolean(ChromePdfViewerFragment.KEY_RESTORE_POSITION_PENDING, pending);
        mChromePdfViewerFragment.setArguments(args);

        if (mView.getParent() == null) {
            return;
        }

        // Add new fragment and load document again.
        loadPdfInternal();
    }

    private void loadPdfInternal() {
        mHasMadeAnyChanges = false;
        if (mUri != null) {
            boolean isFirstLoadAfterUrlChange = mLoadedDocumentGeneration != mDocumentGeneration;
            if (sSkipLoadPdfForTesting) {
                mLoadedDocumentGeneration = mDocumentGeneration;
                if (!PdfUtils.isInlinePdfV2Enabled()) {
                    showFragmentContainerView();
                }
                mIsPdfLoaded = true;
                mHasPendingLoad = false;
            } else {
                if (!mChromePdfViewerFragment.isAdded()) {
                    FragmentTransaction transaction = mFragmentManager.beginTransaction();
                    transaction.add(mFragmentContainerViewId, mChromePdfViewerFragment, mTabId);
                    transaction.commitAllowingStateLoss();
                    mFragmentManager.executePendingTransactions();
                }
                PdfUtils.recordPdfLoad();
                long currentTime = SystemClock.elapsedRealtime();
                mChromePdfViewerFragment.mDocumentLoadStartTimestamp = currentTime;
                if (sLastPdfLoadTimestamp > 0) {
                    PdfUtils.recordPdfLoadInterval(currentTime - sLastPdfLoadTimestamp);
                }
                sLastPdfLoadTimestamp = currentTime;
                mProgressBar.setVisibility(View.GONE);
                int previousLoadedGeneration = mLoadedDocumentGeneration;
                boolean previousIsInitialZoomPass = mIsInitialZoomPass;
                boolean previousIsDefaultZoomPending = mIsDefaultZoomPending;
                try {
                    if (mIsFragmentRestored) {
                        mIsFragmentRestored = false;
                        PdfUtils.recordRecoveredFragmentUriMatches(
                                mUri.equals(mChromePdfViewerFragment.getDocumentUri()));
                    }
                    boolean loadedCurrentDocument = false;
                    if (!mUri.equals(mChromePdfViewerFragment.getDocumentUri())) {
                        mIsInitialZoomPass = true;
                        mIsDefaultZoomPending = false;
                        mLoadedDocumentGeneration = mDocumentGeneration;
                        mChromePdfViewerFragment.setDocumentUri(mUri);
                        mRenderedDocumentUrl = mUrl;
                        mChromePdfViewerFragment.setFilePath(mPdfFilePath);
                        mChromePdfViewerFragment.setFileName(mTitle);
                        mChromePdfViewerFragment.setLoadedUrl(mLoadedUrl);
                        loadedCurrentDocument = true;
                    } else if (isFirstLoadAfterUrlChange
                            && mRenderedDocumentUrl != null
                            && PdfUtils.isPdfUrlMatch(mRenderedDocumentUrl, mUrl)) {
                        // The fragment still holds this document from before the URL change, so
                        // no load or viewport change will follow to reveal the container that
                        // onUrlChanged() hid. Also restore the metadata that onUrlChanged()
                        // cleared.
                        mLoadedDocumentGeneration = mDocumentGeneration;
                        mChromePdfViewerFragment.setFilePath(mPdfFilePath);
                        mChromePdfViewerFragment.setFileName(mTitle);
                        mChromePdfViewerFragment.setLoadedUrl(mLoadedUrl);
                        showFragmentContainerView();
                        loadedCurrentDocument = true;
                    } else if (!isFirstLoadAfterUrlChange) {
                        loadedCurrentDocument = true;
                    }
                    if (loadedCurrentDocument) {
                        if (!PdfUtils.isInlinePdfV2Enabled()) {
                            // Restore visibility in case onUrlChanged() hid the container while
                            // switching documents. When InlinePdfV2 is enabled,
                            // onViewportChanged() (or onDocumentLoadFailed()) reveals the
                            // container after default zoom stabilizes.
                            showFragmentContainerView();
                        }
                        if (mToolbarCoordinator != null && mTitle != null) {
                            mToolbarCoordinator.setTitle(mTitle);
                        }
                    }
                } catch (IllegalArgumentException e) {
                    mLoadedDocumentGeneration = previousLoadedGeneration;
                    mIsInitialZoomPass = previousIsInitialZoomPass;
                    mIsDefaultZoomPending = previousIsDefaultZoomPending;
                    Log.e(TAG, "Load pdf fails due to invalid uri.", e);
                } finally {
                    mIsPdfLoaded = true;
                    mHasPendingLoad = false;
                }
            }
        } else {
            mHasPendingLoad = false;
            mProgressBar.setVisibility(View.GONE);
            onDocumentLoadFailed();
            // TODO(crbug.com/348712628): show some error UI when content URI is null.
            Log.e(TAG, "Uri is null.");
        }
    }

    private void showFragmentContainerView() {
        View fragmentContainerView = mView.findViewById(mFragmentContainerViewId);
        if (fragmentContainerView != null
                && fragmentContainerView.getVisibility() != View.VISIBLE) {
            fragmentContainerView.setVisibility(View.VISIBLE);
        }
    }

    /**
     * Returns the URI of the PDF file and grants read permission to the specified target package.
     * If the target package is null, the assistant package is set as the target.
     *
     * @param isWorkProfile Whether the current profile is a work profile.
     * @param targetPackage The package name to grant URI permission to. If null, the default
     *     assistant package is used.
     * @return The URI of the PDF file, or null if the URI is not available.
     */
    @Override
    public @Nullable Uri getFileUri(boolean isWorkProfile, @Nullable String targetPackage) {
        if (mUri == null) {
            return null;
        }

        if (!PdfUtils.isUriSafeForSharing(mUri, mActivity)) {
            Log.e(TAG, "Blocked getFileUri for unsafe URI: %s", mUri);
            return null;
        }

        if (targetPackage == null) {
            targetPackage = PackageUtils.getDefaultAssistantPackageName(mActivity);
        }

        if (targetPackage != null) {
            mActivity.grantUriPermission(
                    targetPackage, mUri, Intent.FLAG_GRANT_READ_URI_PERMISSION);
        }
        PdfUtils.recordIsWorkProfile(isWorkProfile);
        return mUri;
    }

    @Override
    public @Nullable String requestAssistContent(String filename, boolean isWorkProfile) {
        if (mUri == null) {
            return null;
        }

        if (!PdfUtils.isUriSafeForSharing(mUri, mActivity)) {
            Log.e(TAG, "Blocked requestAssistContent for unsafe URI: %s", mUri);
            return null;
        }

        String structuredData;
        try {
            structuredData =
                    new JSONObject()
                            .put(
                                    JSON_KEY_FILE_METADATA,
                                    new JSONObject()
                                            .put(JSON_KEY_FILE_NAME, filename)
                                            .put(JSON_KEY_FILE_URI, mUri.toString())
                                            .put(JSON_KEY_MIME_TYPE, MimeTypeUtils.PDF_MIME_TYPE)
                                            .put(JSON_KEY_IS_WORK_PROFILE, isWorkProfile))
                            .toString();
        } catch (JSONException e) {
            return null;
        }
        var assistantPackageName = PackageUtils.getDefaultAssistantPackageName(mActivity);
        if (assistantPackageName != null) {
            mActivity.grantUriPermission(
                    assistantPackageName, mUri, Intent.FLAG_GRANT_READ_URI_PERMISSION);
        }
        PdfUtils.recordIsWorkProfile(isWorkProfile);
        return structuredData;
    }

    @Override
    public @Nullable Uri getUri() {
        return mUri;
    }

    @Override
    public boolean isPdfLoaded() {
        return mIsPdfLoaded;
    }

    @Override
    public boolean hasPendingLoad() {
        return mHasPendingLoad && !mIsPdfLoaded;
    }

    @Override
    public void onUrlChanged(String url) {
        if (!PdfUtils.isPdfUrlMatch(mUrl, url)) {
            // The reused page is being retargeted to a different document. Drop all references
            // to the previous document so loadPdfFile() (run on each view attach),
            // FrozenNativePage.freeze() (via getCanonicalFilepath()), and PdfUtils.getPdfInfo()
            // (reparenting) cannot re-display or snapshot the old file under the new URL.
            mDocumentGeneration++;
            resetPendingSaveState();
            mIsDefaultZoomPending = false;
            if (mIsIncognito && mUri != null) {
                PdfContentProvider.removeContentUri(mUri.toString());
            }
            PdfUtils.maybeDeleteTransientFile(mPdfFilePath, mLoadedUrl);
            mPdfFilePath = null;
            mUri = null;
            mLoadedUrl = null;
            mHasPendingLoad = false;
            mTitle = "";
            if (mChromePdfViewerFragment != null) {
                mChromePdfViewerFragment.setFilePath(null);
                mChromePdfViewerFragment.setFileName(null);
                mChromePdfViewerFragment.setLoadedUrl(null);
                mChromePdfViewerFragment.resetPositionState();
            }
            if (mToolbarCoordinator != null) {
                mToolbarCoordinator.setTitle("");
            }
            // Hide the stale document and show the progress bar until the new document loads.
            View fragmentContainerView = mView.findViewById(mFragmentContainerViewId);
            if (fragmentContainerView != null) {
                fragmentContainerView.setVisibility(View.INVISIBLE);
            }
            mProgressBar.setVisibility(View.VISIBLE);
        }
        mUrl = url;
    }

    String getUrlForTesting() {
        return mUrl;
    }

    @Nullable
    String getLoadedUrlForTesting() {
        return mLoadedUrl;
    }

    static void skipLoadPdfForTesting(boolean skipLoadPdfForTesting) {
        var oldValue = sSkipLoadPdfForTesting;
        sSkipLoadPdfForTesting = skipLoadPdfForTesting;
        ResettersForTesting.register(() -> sSkipLoadPdfForTesting = oldValue);
    }

    // Implementation of PdfToolbarActionsDelegate
    /**
     * Navigates to the specified page.
     *
     * @param pageIndex The 0-based index of the page to navigate to.
     */
    @Override
    public void navigateToPage(int pageIndex) {
        if (mChromePdfViewerFragment == null) return;
        mChromePdfViewerFragment.scrollToPage(pageIndex);
    }

    /**
     * Changes the zoom level of the PDF page.
     *
     * @param decrease Whether to decrease the zoom level.
     * @return True if the PDF page can be zoomed out, false otherwise.
     */
    @Override
    public boolean changeZoomLevel(boolean decrease) {
        if (mToolbarCoordinator == null || mChromePdfViewerFragment == null) return false;
        Float nextZoomLevel = mToolbarCoordinator.getNextEngineZoomLevel(/* increase= */ !decrease);
        if (nextZoomLevel == null) return false;
        changeZoomLevel(nextZoomLevel);
        return true;
    }

    /**
     * Resets the zoom level of the PDF page to the default zoom level.
     *
     * @return True if the PDF page was zoomed to the default zoom level, false otherwise.
     */
    @Override
    public boolean resetZoomLevel() {
        if (mToolbarCoordinator == null || mChromePdfViewerFragment == null) return false;
        float defaultZoomLevel = mToolbarCoordinator.getDefaultZoomLevel();
        if (defaultZoomLevel <= 0f) return false;
        changeZoomLevel(defaultZoomLevel);
        return true;
    }

    /**
     * Sets the zoom level to a specified amount.
     *
     * @param zoomLevel The new value of the zoom.
     */
    @Override
    public void changeZoomLevel(float zoomLevel) {
        if (mChromePdfViewerFragment == null) return;
        mIsFitToPageActive = TriState.NOT_SET;
        mLastFitZoom = -1f;
        mChromePdfViewerFragment.zoomTo(zoomLevel);
    }

    /** Enters edit mode if Inline PDF V2 is enabled. */
    @Override
    public void enterEditMode() {
        if (!PdfUtils.isInlinePdfV2EditEnabled()
                || mChromePdfViewerFragment == null
                || !mChromePdfViewerFragment.isAdded()
                || mChromePdfViewerFragment.isEditModeFromToolbar()) {
            return;
        }
        mChromePdfViewerFragment.setIsEditModeFromToolbar(true);
        mChromePdfViewerFragment.resetFormFillingEditModeIfNeeded();
        mChromePdfViewerFragment.setEditModeEnabled(true);
        mChromePdfViewerFragment.setFormFillingEnabled(false);
    }

    /** Exits edit mode and applies any draft edits. */
    @Override
    public void exitEditMode() {
        if (!PdfUtils.isInlinePdfV2EditEnabled()
                || mChromePdfViewerFragment == null
                || !mChromePdfViewerFragment.isAdded()) {
            return;
        }
        if (mIsSaveInProgress) {
            return;
        }
        if (hasUnsavedChanges()) {
            applyDraftEditsIfNeeded();
        } else {
            mChromePdfViewerFragment.setEditModeEnabled(false);
        }
    }

    /**
     * Toggles between "fit to page" and "fit to page width" modes.
     *
     * @param fitToPage Whether to fit to page or fit to page width.
     * @param pageIndex The 0-based index of page to update scaling.
     */
    @Override
    public void toggleFitToPage(boolean fitToPage, int pageIndex) {
        if (mChromePdfViewerFragment == null) return;
        mIsFitToPageActive = fitToPage ? TriState.TRUE : TriState.FALSE;
        mLastFitZoom = -1f;
        mChromePdfViewerFragment.fitToPage(fitToPage, pageIndex, zoom -> mLastFitZoom = zoom);
    }

    @Override
    public void toggleTwoPagesPerRow(
            boolean twoPagesPerRowEnabled, float zoomLevel, int currentPageIndex) {
        assert mToolbarCoordinator != null;
        if (mChromePdfViewerFragment == null) return;
        @TriState int previousFitState = mIsFitToPageActive;
        mLastFitZoom = -1f;
        mChromePdfViewerFragment.setPagesPerRow(twoPagesPerRowEnabled);
        if (previousFitState == TriState.NOT_SET) {
            mIsFitToPageActive = TriState.NOT_SET;
            mChromePdfViewerFragment.zoomTo(zoomLevel);
        } else {
            mIsFitToPageActive = previousFitState;
            mChromePdfViewerFragment.fitToPage(
                    previousFitState == TriState.TRUE,
                    currentPageIndex,
                    zoom -> mLastFitZoom = zoom);
        }
        mChromePdfViewerFragment.scrollToPage(currentPageIndex);
    }

    @Override
    public boolean hasUnsavedChanges() {
        if (mChromePdfViewerFragment == null || !mChromePdfViewerFragment.isAdded()) {
            return false;
        }
        try {
            return mChromePdfViewerFragment.hasUnsavedChanges();
        } catch (IllegalStateException e) {
            return false;
        }
    }

    private boolean isEditModeActive() {
        return mIsEditModeActive;
    }

    @Override
    public void addObserver(Observer observer) {
        mObservers.addObserver(observer);
    }

    @Override
    public void removeObserver(Observer observer) {
        mObservers.removeObserver(observer);
    }

    @Override
    public void download() {
        download(/* includeAnnotations= */ true);
    }

    @Override
    public void download(boolean includeAnnotations) {
        // Null for local PDFs (file:// or content://); non-null for web/blob/data PDFs.
        String downloadUrl = getDownloadUrl();

        // Re-download the original web/blob/data PDF when there are no changes, when annotations
        // are excluded, or as a fallback when V2 is disabled.
        if (!includeAnnotations
                || !PdfUtils.isInlinePdfV2Enabled()
                || (!mIsSaveInProgress && !hasChanges())) {
            if (downloadUrl != null) {
                mNativePageHost.downloadUrl(downloadUrl);
            } else if (PdfUtils.isInlinePdfV2Enabled()) {
                // Local PDFs have no origin URL to re-download and, once edits are saved, the
                // on-device file is the only copy. Run it through the download manager so the
                // standard location picker / Download Home flow applies.
                downloadLocalPdf();
            }
            return;
        }

        if (!queuePostSaveActionIfSaving(
                PostSaveAction.DOWNLOAD, /* pendingPrintRunnable= */ null)) {
            // Otherwise, download the saved local PDF through the download manager.
            downloadLocalPdf();
        }
    }

    @Override
    public @Nullable String getDownloadUrl() {
        String downloadUrl = PdfUtils.getPdfReDownloadUrl(mUrl);
        if (downloadUrl != null) {
            return downloadUrl;
        }
        String decodedUrl = PdfUtils.decodePdfPageUrl(mUrl);
        String candidateUrl = decodedUrl != null ? decodedUrl : mUrl;
        if (candidateUrl != null) {
            GURL gurl = new GURL(candidateUrl);
            if (gurl.isValid()) {
                String scheme = gurl.getScheme();
                if (UrlConstants.BLOB_SCHEME.equalsIgnoreCase(scheme)
                        || UrlConstants.DATA_SCHEME.equalsIgnoreCase(scheme)) {
                    return candidateUrl;
                }
            }
        }
        return null;
    }

    @Override
    public void print() {
        mNativePageHost.print();
    }

    @Override
    public boolean onStartingPrint(Runnable onReady) {
        return PdfUtils.isInlinePdfV2Enabled()
                && queuePostSaveActionIfSaving(PostSaveAction.PRINT, onReady);
    }

    private boolean queuePostSaveActionIfSaving(
            @PostSaveAction int action, @Nullable Runnable pendingPrintRunnable) {
        if (mIsDestroyed) {
            return false;
        }
        // Wait for an in-flight save to finish writing before running the action, even if
        // hasUnsavedChanges() already cleared after onApplyEditsSuccess().
        if (mIsSaveInProgress) {
            mPostSaveAction = action;
            mPendingPrintRunnable = pendingPrintRunnable;
            return true;
        }
        if (mChromePdfViewerFragment != null && hasUnsavedChanges()) {
            // If there are unsaved edits, flush draft edits first before triggering the action.
            mPostSaveAction = action;
            mPendingPrintRunnable = pendingPrintRunnable;
            applyDraftEditsIfNeeded();
            return true;
        }
        return false;
    }

    private void applyDraftEditsIfNeeded() {
        if (mIsDestroyed || mChromePdfViewerFragment == null || mIsSaveInProgress) {
            return;
        }
        mIsSaveInProgress = true;
        int saveGeneration = mSaveGeneration.incrementAndGet();
        mChromePdfViewerFragment.applyDraftEditsForGeneration(saveGeneration);
    }

    private boolean isCurrentSaveGeneration(int saveGeneration) {
        return !mIsDestroyed && saveGeneration == mSaveGeneration.get();
    }

    private void resetPendingSaveState() {
        mIsSaveInProgress = false;
        mPostSaveAction = PostSaveAction.NONE;
        mPendingPrintRunnable = null;
        mSaveGeneration.incrementAndGet();
    }

    private static void closeQuietly(@Nullable ParcelFileDescriptor pfd) {
        if (pfd == null) return;
        try {
            pfd.close();
        } catch (IOException ignored) {
        }
    }

    private static void cleanupStaleSaveOutputs(
            @Nullable File tempFile, @Nullable ParcelFileDescriptor pfd) {
        closeQuietly(pfd);
        if (tempFile != null && tempFile.exists()) {
            tempFile.delete();
        }
    }

    private static boolean isContentOrFileUri(@Nullable String path) {
        if (path == null) return false;
        Uri uri = Uri.parse(path);
        String scheme = uri.getScheme();
        return UrlConstants.CONTENT_SCHEME.equals(scheme)
                || UrlConstants.FILE_SCHEME.equals(scheme);
    }

    private static boolean isChromeFileProviderUri(@Nullable Uri uri) {
        if (uri == null || !uri.isHierarchical()) {
            return false;
        }
        if (!UrlConstants.CONTENT_SCHEME.equals(uri.getScheme())) {
            return false;
        }
        Context context = ContextUtils.getApplicationContext();
        if (context == null) {
            return false;
        }
        String expectedAuthority = context.getPackageName() + ".FileProvider";
        return expectedAuthority.equals(uri.getAuthority());
    }

    /**
     * Downloads the current on-device PDF (annotated or unmodified) through Chrome's download
     * manager so that the standard download flow (location / duplicate dialogs, download message,
     * Download Home) is used.
     */
    private void downloadLocalPdf() {
        Uri downloadUri = null;
        if (mUri != null) {
            // Drop ChromeFileProvider's cache-busting "reload" query: the download loader and the
            // file name generation must see the bare provider URI, while preserving query
            // parameters on external content:// URIs.
            downloadUri =
                    (isChromeFileProviderUri(mUri) && mUri.getQueryParameter("reload") != null)
                            ? mUri.buildUpon().clearQuery().build()
                            : mUri;
        } else if (mPdfFilePath != null) {
            downloadUri =
                    isContentOrFileUri(mPdfFilePath)
                            ? Uri.parse(mPdfFilePath)
                            : Uri.fromFile(new File(mPdfFilePath));
        }
        if (downloadUri == null) return;
        mNativePageHost.downloadLocalFile(downloadUri.toString(), sanitizePdfFileName(mTitle));
    }

    private static String sanitizePdfFileName(@Nullable String title) {
        String filename = (title != null && !title.trim().isEmpty()) ? title.trim() : "document";
        filename = new File(filename).getName().replaceAll("[\\\\/:*?\"<>|]", "_");
        if (filename.isEmpty() || filename.equals(".") || filename.equals("..")) {
            filename = "document";
        }
        if (!filename.toLowerCase(Locale.ROOT).endsWith(".pdf")) {
            filename += ".pdf";
        }
        return filename;
    }

    @Override
    public void onEditButtonVisibilityChanged(boolean visible) {
        mEditButtonVisible = visible;
        updateToolBoxViewVisibility();
    }

    private void updateToolBoxViewVisibility() {
        if (!PdfUtils.isInlinePdfV2Enabled()) return;
        if (mChromePdfViewerFragment != null) {
            mChromePdfViewerFragment.setToolBoxViewVisibility(shouldShowToolBoxView());
        }
    }

    // Implementation of PdfActionsDelegate

    @Override
    public void loadPdfSelectionCoordinator(PdfView pdfView) {
        mPdfSelectionCoordinator = new PdfSelectionCoordinator(mActivity, pdfView);
        if (mToolbarCoordinator != null) {
            pdfView.setFocusable(true);
            pdfView.setFocusableInTouchMode(true);
        }
    }

    @Override
    public void onLinkClicked(Uri uri) {
        String scheme = uri.getScheme();
        if (scheme == null || !ALLOWED_LINK_SCHEMES.contains(scheme.toLowerCase(Locale.ROOT))) {
            PdfUtils.recordHyperlinkClickResult(PdfHyperlinkClickResult.BLOCKED_INVALID_SCHEME);
            return;
        }
        LoadUrlParams params = new LoadUrlParams(uri.toString(), PAGE_TRANSITION_TYPE);
        params.setIsRendererInitiated(true);
        // TODO(crbug.com/484103003): Reconsider initiator origin if renderer initiated is true.
        params.setInitiatorOrigin(Origin.create(new GURL(mUrl)));
        // TODO(crbug.com/548013417): Reuse existing tab for link clicks.
        mNativePageHost.openNewTab(params);
        PdfUtils.recordHyperlinkClickResult(PdfHyperlinkClickResult.SUCCESS_LOAD_INITIATED);
    }

    @Override
    public void onDocumentLoaded(int pageCount) {
        if (mLoadedDocumentGeneration != mDocumentGeneration) return;
        if (mToolbarCoordinator != null && mTitle != null) {
            mToolbarCoordinator.onDocumentLoaded(
                    pageCount, mTitle, /* resetViewState= */ mIsInitialZoomPass);
        }
    }

    @Override
    public void onDocumentLoadFailed() {
        if (mLoadedDocumentGeneration != mDocumentGeneration) return;
        mHasPendingLoad = false;
        showFragmentContainerView();
    }

    @Override
    public void onEditModeChanged(boolean editMode) {
        mIsEditModeActive = editMode;
        if (mToolbarCoordinator != null) {
            mToolbarCoordinator.setEditModeActive(editMode);
        }
        updateToolBoxViewVisibility();
    }

    @Override
    public boolean shouldShowToolBoxView() {
        return PdfUtils.isInlinePdfV2EditEnabled() && !mEditButtonVisible && !mIsEditModeActive;
    }

    @Override
    public boolean isIncognito() {
        return mIsIncognito;
    }

    @Override
    public void onEditsApplied() {
        mHasMadeAnyChanges = true;
        for (Observer observer : mObservers) {
            observer.onHasChangesChanged();
        }
    }

    @Override
    public void onPdfEditsSaved(
            @Nullable File tempFile,
            @Nullable ParcelFileDescriptor pfd,
            int saveGeneration,
            Runnable onDone) {
        if (!isCurrentSaveGeneration(saveGeneration)) {
            cleanupStaleSaveOutputs(tempFile, pfd);
            return;
        }
        updatePdfAfterSave(
                tempFile,
                pfd,
                saveGeneration,
                () -> {
                    @PostSaveAction int postSaveAction = mPostSaveAction;
                    Runnable pendingPrintRunnable = mPendingPrintRunnable;
                    resetPendingSaveState();
                    onEditsApplied();
                    if (onDone != null) {
                        onDone.run();
                    }
                    if (mIsDestroyed) {
                        return;
                    }
                    switch (postSaveAction) {
                        case PostSaveAction.DOWNLOAD:
                            downloadLocalPdf();
                            break;
                        case PostSaveAction.PRINT:
                            if (pendingPrintRunnable != null) {
                                pendingPrintRunnable.run();
                            }
                            break;
                        case PostSaveAction.NONE:
                        default:
                            break;
                    }
                });
    }

    @Override
    public int getSaveGeneration() {
        return mSaveGeneration.get();
    }

    @Override
    public void onPdfEditsSaveFailed(int saveGeneration) {
        ThreadUtils.assertOnUiThread();
        if (!isCurrentSaveGeneration(saveGeneration)) {
            return;
        }
        resetPendingSaveState();
        if (mChromePdfViewerFragment == null
                || mActivity.isFinishing()
                || mActivity.isDestroyed()) {
            return;
        }
        Toast.makeText(mActivity, R.string.pdf_apply_edits_failed, Toast.LENGTH_SHORT).show();
    }

    @Override
    public void onViewportChanged(int pageIndex, float zoomLevel) {
        assert mToolbarCoordinator != null;
        // Ignore viewport changes of a document that has been superseded. The fragment keeps
        // rendering it until the next document is loaded, and it must stay hidden.
        if (mLoadedDocumentGeneration != mDocumentGeneration) return;
        // AndroidX PDF Viewport is not initialized to 100% zoom on the initial pass. For PDF V2, we
        // hide the view until the first viewport change is detected and set to 100% zoom.
        if (PdfUtils.isInlinePdfV2Enabled() && mIsInitialZoomPass) {
            if (mIsDefaultZoomPending) {
                return;
            }
            ChromePdfViewerFragment fragment = mChromePdfViewerFragment;
            if (fragment != null) {
                PdfView pdfView = fragment.mPdfView;
                if (pdfView != null && pdfView.getPdfDocument() != null && pdfView.getWidth() > 0) {
                    mIsDefaultZoomPending = true;
                    final int generation = mDocumentGeneration;
                    fragment.setDefaultZoom(
                            pageIndex,
                            defaultZoom -> {
                                // The document was superseded by onUrlChanged() while its default
                                // zoom was being computed; it must stay hidden.
                                if (generation != mDocumentGeneration) return;
                                mIsInitialZoomPass = false;
                                mIsDefaultZoomPending = false;
                                if (mToolbarCoordinator != null) {
                                    mToolbarCoordinator.setDefaultZoomLevel(defaultZoom);
                                    mToolbarCoordinator.onViewportChanged(pageIndex, defaultZoom);
                                }
                                View fragmentContainerView =
                                        mView.findViewById(mFragmentContainerViewId);
                                if (fragmentContainerView != null
                                        && fragmentContainerView.getVisibility() != View.VISIBLE) {
                                    fragmentContainerView.setVisibility(View.VISIBLE);
                                    pdfView.requestFocus();
                                }
                            });
                    return;
                }
            }
        }
        if (mIsFitToPageActive != TriState.NOT_SET
                && mLastFitZoom >= 0f
                && !MathUtils.areFloatsEqual(zoomLevel, mLastFitZoom)) {
            mIsFitToPageActive = TriState.NOT_SET;
            mLastFitZoom = -1f;
        }
        mToolbarCoordinator.onViewportChanged(pageIndex, zoomLevel);
    }

    private String formatPageSize(PageInfo pageInfo) {
        float widthInches = pageInfo.getWidth() / POINTS_PER_INCH;
        float heightInches = pageInfo.getHeight() / POINTS_PER_INCH;
        int widthMm = Math.round(widthInches * MM_PER_INCH);
        int heightMm = Math.round(heightInches * MM_PER_INCH);

        return String.format(
                Locale.getDefault(),
                "%.2f × %.2f in (%d × %d mm)",
                widthInches,
                heightInches,
                widthMm,
                heightMm);
    }

    private String formatFileSize(long bytes) {
        return Formatter.formatFileSize(mActivity, bytes);
    }

    private String formatTimestamp(long timestamp) {
        if (timestamp <= 0) {
            return mActivity.getString(R.string.pdf_properties_value_unknown);
        }
        return DateFormat.getDateTimeInstance(DateFormat.MEDIUM, DateFormat.SHORT)
                .format(new Date(timestamp));
    }

    private String formatFastWebView(int linearizationStatus) {
        return switch (linearizationStatus) {
            case PdfDocument.LINEARIZATION_STATUS_LINEARIZED ->
                    mActivity.getString(R.string.pdf_properties_fast_web_view_yes);
            case PdfDocument.LINEARIZATION_STATUS_NOT_LINEARIZED ->
                    mActivity.getString(R.string.pdf_properties_fast_web_view_no);
            default -> mActivity.getString(R.string.pdf_properties_value_unknown);
        };
    }

    @Override
    public void showDocumentProperties() {
        if (mChromePdfViewerFragment == null) return;
        PdfView pdfView = mChromePdfViewerFragment.mPdfView;
        // pdfDocument can legitimately be null during tab teardown or concurrent switches.
        if (pdfView == null || pdfView.getPdfDocument() == null) return;

        Context appContext = mActivity.getApplicationContext();
        Uri uri = mUri;
        String fallbackFileName = mTitle;
        String pdfFilePath = mPdfFilePath;
        WeakReference<PdfCoordinator> weakSelf = new WeakReference<>(this);

        mChromePdfViewerFragment.runWithPageInfo(
                0,
                pageInfo -> {
                    if (pageInfo == null) return;
                    // Fetch properties on a background thread to avoid UI thread block
                    PostTask.postTask(
                            TaskTraits.USER_VISIBLE,
                            () -> {
                                PdfDocumentPropertiesFetcher.DocProperties fileProps =
                                        PdfDocumentPropertiesFetcher.getDocProperties(
                                                appContext,
                                                uri,
                                                fallbackFileName,
                                                pdfFilePath,
                                                mIsIncognito);
                                // Post back to UI thread to show dialog
                                ThreadUtils.postOnUiThread(
                                        () -> {
                                            PdfCoordinator self = weakSelf.get();
                                            if (self != null) {
                                                self.displayPropertiesDialog(pageInfo, fileProps);
                                            }
                                        });
                            });
                });
    }

    private void displayPropertiesDialog(
            PageInfo pageInfo, PdfDocumentPropertiesFetcher.DocProperties fileProps) {
        if (mActivity == null || mActivity.isFinishing() || mActivity.isDestroyed()) return;
        if (mChromePdfViewerFragment == null) return; // Abort if PdfCoordinator was destroyed

        String fileName = fileProps.mFileName;
        String fileSize = formatFileSize(fileProps.mFileSize);
        String created = formatTimestamp(fileProps.mCreationTime);
        String modified = formatTimestamp(fileProps.mLastModified);

        int pageCount = 0;
        int linearizationStatus = PdfDocument.LINEARIZATION_STATUS_UNKNOWN;
        PdfDocument pdfDocument =
                mChromePdfViewerFragment.mPdfView != null
                        ? mChromePdfViewerFragment.mPdfView.getPdfDocument()
                        : null;
        if (pdfDocument != null) {
            try {
                pageCount = pdfDocument.getPageCount();
                linearizationStatus = pdfDocument.getLinearizationStatus();
            } catch (PdfDocument.DocumentClosedException | UnsupportedOperationException e) {
                Log.w(TAG, "Failed to read PDF document properties", e);
            }
        }
        String pageCountStr = String.valueOf(pageCount);
        String pageSizeStr = formatPageSize(pageInfo);
        String fastWebViewStr = formatFastWebView(linearizationStatus);

        View dialogView =
                LayoutInflater.from(mActivity).inflate(R.layout.pdf_properties_dialog, null);

        ((TextView) dialogView.findViewById(R.id.file_name_value)).setText(fileName);
        ((TextView) dialogView.findViewById(R.id.file_size_value)).setText(fileSize);
        ((TextView) dialogView.findViewById(R.id.created_value)).setText(created);
        ((TextView) dialogView.findViewById(R.id.modified_value)).setText(modified);
        ((TextView) dialogView.findViewById(R.id.page_count_value)).setText(pageCountStr);
        ((TextView) dialogView.findViewById(R.id.page_size_value)).setText(pageSizeStr);
        ((TextView) dialogView.findViewById(R.id.fast_web_view_value)).setText(fastWebViewStr);

        if (mActivity instanceof ModalDialogManagerHolder holder) {
            ModalDialogManager modalDialogManager = holder.getModalDialogManager();
            showModalDialog(modalDialogManager, dialogView);
        } else {
            showAlertDialog(dialogView);
        }
    }

    private void showModalDialog(ModalDialogManager manager, View customView) {
        ModalDialogProperties.Controller controller =
                new ModalDialogProperties.Controller() {
                    @Override
                    public void onDismiss(
                            PropertyModel model, @DialogDismissalCause int dismissalCause) {
                        if (mModalDialogModel == model) {
                            mModalDialogModel = null;
                        }
                    }

                    @Override
                    public void onClick(PropertyModel model, int buttonType) {
                        if (buttonType == ModalDialogProperties.ButtonType.POSITIVE) {
                            manager.dismissDialog(
                                    model, DialogDismissalCause.POSITIVE_BUTTON_CLICKED);
                        }
                    }
                };

        PropertyModel model =
                new PropertyModel.Builder(ModalDialogProperties.ALL_KEYS)
                        .with(ModalDialogProperties.CONTROLLER, controller)
                        .with(ModalDialogProperties.CANCEL_ON_TOUCH_OUTSIDE, true)
                        .with(ModalDialogProperties.CUSTOM_VIEW, customView)
                        .with(ModalDialogProperties.WRAP_CUSTOM_VIEW_IN_SCROLLABLE, true)
                        .with(
                                ModalDialogProperties.TITLE,
                                mActivity.getString(R.string.pdf_document_properties))
                        .with(
                                ModalDialogProperties.POSITIVE_BUTTON_TEXT,
                                mActivity.getResources(),
                                R.string.pdf_properties_close)
                        .with(
                                ModalDialogProperties.BUTTON_STYLES,
                                ModalDialogProperties.ButtonStyles.PRIMARY_FILLED_NO_NEGATIVE)
                        .build();

        mModalDialogModel = model;
        manager.showDialog(model, ModalDialogType.TAB);
    }

    private void showAlertDialog(View dialogView) {
        if (mAlertDialog != null) {
            if (mAlertDialogCancelRunnable != null) {
                Runnable cancelRunnable = mAlertDialogCancelRunnable;
                mAlertDialogCancelRunnable = null;
                cancelRunnable.run();
            }
            mAlertDialog.dismiss();
        }
        mAlertDialog =
                new AlertDialog.Builder(mActivity)
                        .setTitle(R.string.pdf_document_properties)
                        .setView(dialogView)
                        .setPositiveButton(
                                R.string.pdf_properties_close, (dialog, which) -> dialog.dismiss())
                        .setOnDismissListener(
                                dialog -> {
                                    if (mAlertDialog == dialog) {
                                        mAlertDialog = null;
                                    }
                                })
                        .show();
    }

    @Nullable
    AlertDialog getAlertDialogForTesting() {
        return mAlertDialog;
    }

    @Nullable
    PdfToolbarCoordinator getToolbarCoordinatorForTesting() {
        return mToolbarCoordinator;
    }

    @TriState
    int getIsFitToPageActiveForTesting() {
        return mIsFitToPageActive;
    }

    void setIsFitToPageActiveForTesting(@TriState int isFitToPageActive) {
        mIsFitToPageActive = isFitToPageActive;
    }

    float getLastFitZoomForTesting() {
        return mLastFitZoom;
    }

    void setLastFitZoomForTesting(float lastFitZoom) {
        mLastFitZoom = lastFitZoom;
    }

    private void showLeaveConfirmationDialog(Runnable onProceed, Runnable onCancel) {
        if (mActivity == null || mActivity.isFinishing() || mActivity.isDestroyed()) {
            onProceed.run();
            return;
        }
        mNativePageHost.selectTab();
        ModalDialogManager modalDialogManager = null;
        if (mActivity instanceof ModalDialogManagerHolder holder) {
            modalDialogManager = holder.getModalDialogManager();
        }
        if (mModalDialogModel != null && modalDialogManager != null) {
            modalDialogManager.dismissDialog(
                    mModalDialogModel, DialogDismissalCause.ACTION_ON_CONTENT);
            mModalDialogModel = null;
        }
        if (mAlertDialog != null) {
            if (mAlertDialogCancelRunnable != null) {
                Runnable cancelRunnable = mAlertDialogCancelRunnable;
                mAlertDialogCancelRunnable = null;
                cancelRunnable.run();
            }
            mAlertDialog.dismiss();
            mAlertDialog = null;
        }
        Runnable onProceedWithMetric =
                () -> {
                    PdfUtils.recordDiscardAnnotations();
                    discardChanges();
                    resetLoadState();
                    if (onProceed != null) {
                        onProceed.run();
                    }
                };
        if (modalDialogManager != null) {
            showUnsavedChangesModalDialog(
                    modalDialogManager,
                    R.string.pdf_unsaved_changes_dialog_leave_title,
                    R.string.pdf_unsaved_changes_dialog_leave_button,
                    onProceedWithMetric,
                    onCancel);
        } else {
            showUnsavedChangesAlertDialog(
                    R.string.pdf_unsaved_changes_dialog_leave_title,
                    R.string.pdf_unsaved_changes_dialog_leave_button,
                    onProceedWithMetric,
                    onCancel);
        }
    }

    private void showUnsavedChangesModalDialog(
            ModalDialogManager manager,
            @StringRes int titleResId,
            @StringRes int positiveButtonResId,
            Runnable onProceed,
            @Nullable Runnable onCancel) {
        ModalDialogProperties.Controller controller =
                new ModalDialogProperties.Controller() {
                    @Override
                    public void onDismiss(
                            PropertyModel model, @DialogDismissalCause int dismissalCause) {
                        if (mModalDialogModel == model) {
                            mModalDialogModel = null;
                        }
                        if (onCancel != null
                                && dismissalCause != DialogDismissalCause.POSITIVE_BUTTON_CLICKED
                                && dismissalCause != DialogDismissalCause.ACTIVITY_DESTROYED
                                && dismissalCause != DialogDismissalCause.TAB_DESTROYED
                                && dismissalCause != DialogDismissalCause.WEB_CONTENTS_DESTROYED) {
                            onCancel.run();
                        }
                    }

                    @Override
                    public void onClick(PropertyModel model, int buttonType) {
                        if (buttonType == ModalDialogProperties.ButtonType.POSITIVE) {
                            manager.dismissDialog(
                                    model, DialogDismissalCause.POSITIVE_BUTTON_CLICKED);
                            onProceed.run();
                        } else if (buttonType == ModalDialogProperties.ButtonType.NEGATIVE) {
                            manager.dismissDialog(
                                    model, DialogDismissalCause.NEGATIVE_BUTTON_CLICKED);
                        }
                    }
                };

        PropertyModel model =
                new PropertyModel.Builder(ModalDialogProperties.ALL_KEYS)
                        .with(ModalDialogProperties.CONTROLLER, controller)
                        .with(ModalDialogProperties.CANCEL_ON_TOUCH_OUTSIDE, true)
                        .with(ModalDialogProperties.TITLE, mActivity.getString(titleResId))
                        .with(
                                ModalDialogProperties.MESSAGE_PARAGRAPH_1,
                                mActivity.getString(R.string.pdf_unsaved_changes_dialog_message))
                        .with(
                                ModalDialogProperties.POSITIVE_BUTTON_TEXT,
                                mActivity.getResources(),
                                positiveButtonResId)
                        .with(
                                ModalDialogProperties.NEGATIVE_BUTTON_TEXT,
                                mActivity.getResources(),
                                R.string.pdf_unsaved_changes_dialog_cancel_button)
                        .with(
                                ModalDialogProperties.BUTTON_STYLES,
                                ModalDialogProperties.ButtonStyles.PRIMARY_FILLED_NEGATIVE_OUTLINE)
                        .build();

        mModalDialogModel = model;
        manager.showDialog(model, ModalDialogType.TAB);
    }

    private void showUnsavedChangesAlertDialog(
            @StringRes int titleResId,
            @StringRes int positiveButtonResId,
            Runnable onProceed,
            @Nullable Runnable onCancel) {
        if (mAlertDialog != null) {
            if (mAlertDialogCancelRunnable != null) {
                Runnable cancelRunnable = mAlertDialogCancelRunnable;
                mAlertDialogCancelRunnable = null;
                cancelRunnable.run();
            }
            mAlertDialog.dismiss();
            mAlertDialog = null;
        }
        mAlertDialogCancelRunnable = onCancel;
        mAlertDialog =
                new AlertDialog.Builder(mActivity)
                        .setTitle(titleResId)
                        .setMessage(R.string.pdf_unsaved_changes_dialog_message)
                        .setPositiveButton(
                                positiveButtonResId,
                                (dialog, which) -> {
                                    mAlertDialogCancelRunnable = null;
                                    dialog.dismiss();
                                    onProceed.run();
                                })
                        .setNegativeButton(
                                R.string.pdf_unsaved_changes_dialog_cancel_button,
                                (dialog, which) -> {
                                    mAlertDialogCancelRunnable = null;
                                    dialog.dismiss();
                                    if (onCancel != null) {
                                        onCancel.run();
                                    }
                                })
                        .setOnCancelListener(
                                dialog -> {
                                    if (mAlertDialogCancelRunnable != null) {
                                        Runnable cancelRunnable = mAlertDialogCancelRunnable;
                                        mAlertDialogCancelRunnable = null;
                                        cancelRunnable.run();
                                    }
                                })
                        .setOnDismissListener(
                                dialog -> {
                                    if (mAlertDialog == dialog) {
                                        mAlertDialog = null;
                                        mAlertDialogCancelRunnable = null;
                                    }
                                })
                        .show();
    }
}
