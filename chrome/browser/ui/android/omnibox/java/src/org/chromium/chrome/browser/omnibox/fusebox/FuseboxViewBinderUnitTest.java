// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.omnibox.fusebox;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotEquals;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertSame;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.doReturn;
import static org.mockito.Mockito.lenient;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.verify;
import static org.robolectric.Shadows.shadowOf;

import android.app.Activity;
import android.content.pm.ApplicationInfo;
import android.content.res.ColorStateList;
import android.content.res.Resources;
import android.graphics.Bitmap;
import android.graphics.Color;
import android.graphics.Rect;
import android.graphics.drawable.BitmapDrawable;
import android.graphics.drawable.Drawable;
import android.text.TextUtils;
import android.text.TextUtils.TruncateAt;
import android.view.LayoutInflater;
import android.view.View;
import android.view.View.MeasureSpec;
import android.view.ViewGroup;
import android.view.ViewGroup.MarginLayoutParams;
import android.widget.FrameLayout;
import android.widget.ImageView;
import android.widget.TextView;

import androidx.annotation.DrawableRes;
import androidx.annotation.IntDef;
import androidx.constraintlayout.widget.ConstraintLayout;
import androidx.constraintlayout.widget.ConstraintSet;

import org.jni_zero.JniUniquePtr;
import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;
import org.robolectric.Robolectric;
import org.robolectric.Shadows;
import org.robolectric.android.controller.ActivityController;
import org.robolectric.annotation.Config;

import org.chromium.base.Callback;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.chrome.browser.omnibox.R;
import org.chromium.chrome.browser.omnibox.fusebox.Fusebox.CurrentTabPlacement;
import org.chromium.chrome.browser.omnibox.fusebox.Fusebox.FuseboxLayoutMode;
import org.chromium.chrome.browser.omnibox.fusebox.Fusebox.FuseboxState;
import org.chromium.chrome.browser.omnibox.fusebox.Fusebox.PopupState;
import org.chromium.chrome.browser.omnibox.fusebox.FuseboxProperties.AnchoringMode;
import org.chromium.chrome.browser.omnibox.fusebox.FuseboxProperties.BackgroundStyle;
import org.chromium.chrome.browser.omnibox.fusebox.PopupButtonData.PopupButtonType;
import org.chromium.chrome.browser.omnibox.styles.OmniboxResourceProvider;
import org.chromium.chrome.browser.ui.theme.BrandedColorScheme;
import org.chromium.components.browser_ui.styles.ChromeColors;
import org.chromium.components.browser_ui.widget.highlight.ViewHighlighterTestUtils;
import org.chromium.components.omnibox.AutocompleteRequestType;
import org.chromium.components.omnibox.IconResourceIdsProtoIntDef.IconResourceIds;
import org.chromium.components.omnibox.OmniboxFeatureList;
import org.chromium.components.omnibox.OmniboxFeatures;
import org.chromium.components.omnibox.OmniboxIconBridge;
import org.chromium.components.omnibox.OmniboxIconBridge.NativeOmniboxIconBridge;
import org.chromium.components.omnibox.OmniboxIconBridge.RenderedIcon;
import org.chromium.components.omnibox.OmniboxIconBridgeJni;
import org.chromium.ui.KeyboardVisibilityDelegate;
import org.chromium.ui.UiUtils;
import org.chromium.ui.base.TestActivity;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.ui.modelutil.PropertyModel;
import org.chromium.ui.modelutil.PropertyModelChangeProcessor;
import org.chromium.ui.modelutil.SimpleRecyclerViewAdapter;
import org.chromium.ui.widget.AnchoredPopupWindow;

import java.lang.annotation.Retention;
import java.lang.annotation.RetentionPolicy;
import java.util.List;

/** Unit tests for {@link FuseboxViewBinder}. */
@RunWith(BaseRobolectricTestRunner.class)
public class FuseboxViewBinderUnitTest {
    @IntDef({
        Variant.DEFAULT,
        Variant.COMPACT,
    })
    @Retention(RetentionPolicy.SOURCE)
    private @interface Variant {
        int DEFAULT = 0;
        int COMPACT = 1;
    }

    private static final String LONG_REQUEST_TYPE_LABEL =
            "A very long localized AI Mode request type label ".repeat(5);

    @Rule
    public final MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Mock private AnchoredPopupWindow mPopupWindow;
    @Mock private DynamicRectProvider mDynamicRectProvider;
    @Mock private WindowAndroid mWindowAndroid;
    @Mock private KeyboardVisibilityDelegate mKeyboardVisibilityDelegate;
    @Mock private Runnable mRunnable;
    @Mock private Callback<PopupButtonData> mOnClickCallback;
    @Mock private SimpleRecyclerViewAdapter mSimpleRecyclerViewAdapter;
    @Mock private OmniboxIconBridge.Natives mIconBridgeJni;
    @Mock private JniUniquePtr<NativeOmniboxIconBridge> mNativeIconBridge;

    private final PropertyModel mModel = new PropertyModel(FuseboxProperties.ALL_KEYS);

    private ActivityController<TestActivity> mActivityController;
    private FuseboxViewHolder mViewHolder;
    private FuseboxPopup mPopup;
    private FuseboxViewBinder mBinder;
    private OmniboxResourceProvider mResourceProvider;
    private final Bitmap mNativeIconBitmap = Bitmap.createBitmap(1, 1, Bitmap.Config.ARGB_8888);

    @Before
    public void setUp() {
        OmniboxIconBridgeJni.setInstanceForTesting(mIconBridgeJni);
        lenient().doReturn(mNativeIconBridge).when(mIconBridgeJni).init(any());
        mActivityController = Robolectric.buildActivity(TestActivity.class).setup();
        Activity activity = mActivityController.get();
        // Views resolve LAYOUT_DIRECTION_RTL only when the application declares RTL support.
        activity.getApplicationInfo().flags |= ApplicationInfo.FLAG_SUPPORTS_RTL;

        // Initialize location bar layout.
        ConstraintLayout parent = new ConstraintLayout(activity);
        LayoutInflater.from(activity).inflate(R.layout.location_bar, parent);

        ViewGroup popupView =
                (ViewGroup)
                        LayoutInflater.from(activity)
                                .inflate(R.layout.fusebox_context_popup, /* root= */ null);
        lenient().doReturn(popupView).when(mPopupWindow).getContentView();

        lenient().doReturn(null).when(mWindowAndroid).getInsetObserver();
        lenient().doReturn(mKeyboardVisibilityDelegate).when(mWindowAndroid).getKeyboardDelegate();
        mPopup =
                new FuseboxPopup(
                        activity,
                        mWindowAndroid,
                        mPopupWindow,
                        popupView,
                        mDynamicRectProvider,
                        /* isBottomSheet= */ false,
                        /* useCarousel= */ false,
                        /* useScrollableCarousel= */ false,
                        CurrentTabPlacement.WITH_ATTACHMENTS);
        mViewHolder = new FuseboxViewHolder(parent, mPopup);

        // Initialize workable defaults.
        mModel.set(FuseboxProperties.PLUS_BUTTON_VISIBLE, true);
        mModel.set(FuseboxProperties.FUSEBOX_STATE, FuseboxState.EXPANDED);
        mModel.set(FuseboxProperties.REQUEST_TYPE, AutocompleteRequestType.SEARCH);
        mModel.set(FuseboxProperties.REQUEST_TYPE_BUTTON_TEXT, "test label");
        mModel.set(FuseboxProperties.REQUEST_TYPE_BUTTON_VISIBLE, false);
        mModel.set(FuseboxProperties.COLOR_SCHEME, BrandedColorScheme.APP_DEFAULT);
        mModel.set(FuseboxProperties.FUSEBOX_LAYOUT_MODE, FuseboxLayoutMode.TOOLBAR);
        mModel.set(FuseboxProperties.ANCHORING_MODE, AnchoringMode.TOOLBAR_MULTI_LINE);
        mModel.set(
                FuseboxProperties.PLUS_BUTTON_BACKGROUND_STYLE,
                BackgroundStyle.INTERACT_ONLY_SMALL);

        mResourceProvider = new OmniboxResourceProvider(activity, BrandedColorScheme.APP_DEFAULT);
        mBinder = new FuseboxViewBinder(mResourceProvider);
        PropertyModelChangeProcessor.create(mModel, mViewHolder, mBinder::bind);
        // Drop drawables cached during setUp() so Robolectric's createdFromResId is preserved.
        mResourceProvider.getDrawableCacheForTesting().clear();
    }

    @After
    public void tearDown() {
        mActivityController.close();
    }

    /**
     * Shows the request-type chip with {@code requestTypeLabel}, configures bottom-row end button
     * visibility, and measures and lays out {@code parent} at an exact {@code widthPx} and {@code
     * AT_MOST} 400px height.
     */
    private static void layoutLocationBar(
            ConstraintLayout parent,
            int widthPx,
            int layoutDirection,
            String requestTypeLabel,
            int micVisibility,
            int lensVisibility,
            int navigateVisibility) {
        TextView requestType = parent.findViewById(R.id.fusebox_request_type);
        requestType.setText(requestTypeLabel);
        requestType.setVisibility(View.VISIBLE);
        parent.findViewById(R.id.fusebox_plus_button).setVisibility(View.VISIBLE);
        parent.findViewById(R.id.mic_button).setVisibility(micVisibility);
        parent.findViewById(R.id.lens_camera_button).setVisibility(lensVisibility);
        parent.findViewById(R.id.navigate_button).setVisibility(navigateVisibility);
        parent.setLayoutDirection(layoutDirection);
        int widthSpec = MeasureSpec.makeMeasureSpec(widthPx, MeasureSpec.EXACTLY);
        int heightSpec = MeasureSpec.makeMeasureSpec(400, MeasureSpec.AT_MOST);
        parent.measure(widthSpec, heightSpec);
        parent.layout(0, 0, widthPx, parent.getMeasuredHeight());
    }

    private void layoutFusebox(
            int widthPx,
            int layoutDirection,
            String requestTypeLabel,
            int micVisibility,
            int navigateVisibility) {
        layoutLocationBar(
                mViewHolder.parentView,
                widthPx,
                layoutDirection,
                requestTypeLabel,
                micVisibility,
                View.GONE,
                navigateVisibility);
    }

    private int getRequestTypeEndMargin() {
        return ((MarginLayoutParams) mViewHolder.requestType.getLayoutParams()).getMarginEnd();
    }

    /** Inflates a desktop-density location bar and binds {@link AnchoringMode#POPOVER}. */
    private ConstraintLayout createDesktopTabletPopoverLocationBar() {
        Activity activity = mActivityController.get();
        activity.getTheme()
                .applyStyle(R.style.ThemeOverlay_BrowserUI_DesktopDensity, /* force= */ true);
        activity.getTheme()
                .applyStyle(
                        R.style.ThemeOverlay_BrowserUI_DesktopDensity_TabStrip, /* force= */ true);
        ConstraintLayout parent = new ConstraintLayout(activity);
        parent.setId(R.id.location_bar);
        LayoutInflater.from(activity).inflate(R.layout.location_bar, parent);
        FuseboxViewHolder desktopHolder = new FuseboxViewHolder(parent, mPopup);
        mModel.set(FuseboxProperties.ANCHORING_MODE, AnchoringMode.POPOVER);
        mBinder.bind(mModel, desktopHolder, FuseboxProperties.ANCHORING_MODE);
        return parent;
    }

    private View getDynamicButton(FuseboxPopup popup, int index) {
        ViewGroup group = popup.mAccordionContainer;
        int headerIndex = group.indexOfChild(popup.mModelsHeader);
        return group.getChildAt(headerIndex + 1 + index);
    }

    private View getDynamicButton(int index) {
        return getDynamicButton(mPopup, index);
    }

    private View getDynamicToolButton(int index) {
        ViewGroup group = mPopup.mAccordionContainer;
        int headerIndex = group.indexOfChild(mPopup.mToolsHeader);
        return group.getChildAt(headerIndex + 1 + index);
    }

    private FuseboxViewHolder createViewHolder(
            boolean isBottomSheet,
            boolean useCarousel,
            boolean useScrollableCarousel,
            @CurrentTabPlacement int currentTabPlacement) {
        Activity activity = mActivityController.get();
        ViewGroup popupView =
                (ViewGroup)
                        LayoutInflater.from(activity)
                                .inflate(R.layout.fusebox_context_popup, /* root= */ null);
        FuseboxPopup popup =
                new FuseboxPopup(
                        activity,
                        mWindowAndroid,
                        mPopupWindow,
                        popupView,
                        mDynamicRectProvider,
                        isBottomSheet,
                        useCarousel,
                        useScrollableCarousel,
                        currentTabPlacement);
        return new FuseboxViewHolder(mViewHolder.parentView, popup);
    }

    private FuseboxViewHolder createBottomSheetViewHolder() {
        return createViewHolder(
                /* isBottomSheet= */ true,
                /* useCarousel= */ true,
                /* useScrollableCarousel= */ true,
                CurrentTabPlacement.WITH_ATTACHMENTS);
    }

    private PropertyModel createBottomSheetModel() {
        return new PropertyModel.Builder(FuseboxProperties.ALL_KEYS)
                .with(FuseboxProperties.ANCHORING_MODE, AnchoringMode.TOOLBAR_MULTI_LINE)
                .with(FuseboxProperties.COLOR_SCHEME, BrandedColorScheme.APP_DEFAULT)
                .with(FuseboxProperties.FUSEBOX_LAYOUT_MODE, FuseboxLayoutMode.TOOLBAR)
                .with(FuseboxProperties.FUSEBOX_STATE, FuseboxState.EXPANDED)
                .with(FuseboxProperties.NAVIGATE_BUTTON_CONTENT_DESCRIPTION, "test a11y text")
                .with(
                        FuseboxProperties.PLUS_BUTTON_BACKGROUND_STYLE,
                        BackgroundStyle.INTERACT_ONLY_SMALL)
                .with(FuseboxProperties.PLUS_BUTTON_VISIBLE, true)
                .with(FuseboxProperties.POPUP_IS_BOTTOM_SHEET, true)
                .with(FuseboxProperties.REQUEST_TYPE, AutocompleteRequestType.SEARCH)
                .with(
                        FuseboxProperties.REQUEST_TYPE_BUTTON_ICON_ID,
                        IconResourceIds.SEARCH_LOUPE_WITH_SPARKLE)
                .with(FuseboxProperties.REQUEST_TYPE_BUTTON_TEXT, "test label")
                .with(FuseboxProperties.REQUEST_TYPE_BUTTON_VISIBLE, false)
                .build();
    }

    private void setColorScheme(@BrandedColorScheme int scheme) {
        mResourceProvider.setBrandedColorScheme(scheme);
        mModel.set(FuseboxProperties.COLOR_SCHEME, scheme);
    }

    private void addModelButton(PropertyModel model, FuseboxViewHolder viewHolder) {
        PopupButtonData buttonData =
                new PopupButtonData.Builder().setType(PopupButtonType.MODEL).build();
        model.set(FuseboxProperties.POPUP_MODEL_BUTTON_DATA_LIST, List.of(buttonData));
        if (viewHolder != mViewHolder) {
            mBinder.bind(model, viewHolder, FuseboxProperties.POPUP_MODEL_BUTTON_DATA_LIST);
        }
    }

    private void addModelButton(FuseboxViewHolder viewHolder) {
        addModelButton(mModel, viewHolder);
    }

    private void addModelButton() {
        addModelButton(mViewHolder);
    }

    private void configureFusebox(@Variant int testCase, @AutocompleteRequestType int requestType) {
        // Reflect the active state of the fusebox toolbar.
        mModel.set(
                FuseboxProperties.FUSEBOX_STATE,
                testCase == Variant.COMPACT ? FuseboxState.COMPACT : FuseboxState.EXPANDED);
        mModel.set(
                FuseboxProperties.ANCHORING_MODE,
                testCase == Variant.COMPACT
                        ? AnchoringMode.TOOLBAR_SINGLE_LINE
                        : AnchoringMode.TOOLBAR_MULTI_LINE);
        mModel.set(FuseboxProperties.REQUEST_TYPE, requestType);
        mModel.set(FuseboxProperties.REQUEST_TYPE_BUTTON_TEXT, "test label");
        mModel.set(FuseboxProperties.REQUEST_TYPE_BUTTON_VISIBLE, false);
    }

    private void assertStartDrawable(@DrawableRes int expectedResId) {
        Drawable startDrawable = mViewHolder.requestType.getCompoundDrawablesRelative()[0];
        assertNotNull(startDrawable);
        assertEquals(expectedResId, shadowOf(startDrawable).getCreatedFromResId());
    }

    private static void assertIconSize(View button, int expectedSizePx) {
        ViewGroup.LayoutParams params = button.findViewById(R.id.start_icon).getLayoutParams();
        assertEquals(expectedSizePx, params.width);
        assertEquals(expectedSizePx, params.height);
    }

    /**
     * Initializes native icons and makes the native icon source return the same icon for every icon
     * id and size.
     */
    private void stubNativeIcon(boolean isMultiColor) {
        mResourceProvider.onNativeInitialized();
        doReturn(new RenderedIcon(mNativeIconBitmap, isMultiColor))
                .when(mIconBridgeJni)
                .getIcon(any(), anyInt(), anyInt());
    }

    /** Returns fresh data so the model rebinds the tool even on consecutive opens. */
    private static PopupButtonData createHighlightedTool() {
        return new PopupButtonData.Builder()
                .setType(PopupButtonType.TOOL)
                .setHighlighted(true)
                .build();
    }

    /**
     * Attaches the popup content view to {@code popupHost} and returns the highlighted tool row.
     */
    private View attachPopupWithHighlightedTool(ViewGroup popupHost) {
        mModel.set(FuseboxProperties.POPUP_TOOL_BUTTON_DATA_LIST, List.of(createHighlightedTool()));
        mModel.set(FuseboxProperties.POPUP_STATE, PopupState.FLOATING);
        popupHost.addView(mPopup.mScrollView);
        return getDynamicToolButton(0);
    }

    /** Shows a single tool button with {@code iconId} and returns its icon view. */
    private ImageView showToolButton(@IconResourceIds int iconId) {
        PopupButtonData buttonData =
                new PopupButtonData.Builder()
                        .setType(PopupButtonType.TOOL)
                        .setIconId(iconId)
                        .build();
        mModel.set(FuseboxProperties.POPUP_TOOL_BUTTON_DATA_LIST, List.of(buttonData));
        return getDynamicToolButton(0).findViewById(R.id.start_icon);
    }

    private void assertShowsNativeIcon(Drawable drawable) {
        assertNotNull(drawable);
        assertEquals(mNativeIconBitmap, ((BitmapDrawable) drawable).getBitmap());
    }

    private static void assertVerticalMargins(View row, int expectedMarginPx) {
        ViewGroup.MarginLayoutParams params = (ViewGroup.MarginLayoutParams) row.getLayoutParams();
        assertEquals(expectedMarginPx, params.topMargin);
        assertEquals(expectedMarginPx, params.bottomMargin);
    }

    @Test
    public void plusButtonVisible_setsVisibility() {
        mModel.set(FuseboxProperties.REQUEST_TYPE, AutocompleteRequestType.AI_MODE);
        mModel.set(FuseboxProperties.PLUS_BUTTON_VISIBLE, true);
        assertEquals(View.VISIBLE, mViewHolder.plusButton.getVisibility());

        mModel.set(FuseboxProperties.PLUS_BUTTON_VISIBLE, false);
        assertEquals(View.GONE, mViewHolder.plusButton.getVisibility());
    }

    @Test
    public void attachmentsVisible_setsVisibilityAndTogglesSwitch() {
        mModel.set(FuseboxProperties.ATTACHMENTS_VISIBLE, true);
        assertEquals(View.VISIBLE, mViewHolder.attachmentsView.getVisibility());

        mModel.set(FuseboxProperties.ATTACHMENTS_VISIBLE, false);
        assertEquals(View.GONE, mViewHolder.attachmentsView.getVisibility());
    }

    @Test
    public void adapter_isSet() {
        mModel.set(FuseboxProperties.ADAPTER, mSimpleRecyclerViewAdapter);
        assertEquals(mSimpleRecyclerViewAdapter, mViewHolder.attachmentsView.getAdapter());
    }

    @Test
    public void plusButtonClickListener_isCalled() {
        mModel.set(FuseboxProperties.PLUS_BUTTON_CLICKED, mRunnable);

        mViewHolder.plusButton.performClick();
        verify(mRunnable).run();
    }

    @Test
    public void cameraButtonClickListener_isCalled() {
        mModel.set(FuseboxProperties.POPUP_ATTACH_CAMERA_CLICKED, mRunnable);

        mPopup.mCameraButton.performClick();
        verify(mRunnable).run();
    }

    @Test
    public void galleryButtonClickListener_isCalled() {
        mModel.set(FuseboxProperties.POPUP_ATTACH_GALLERY_CLICKED, mRunnable);

        mPopup.mGalleryButton.performClick();
        verify(mRunnable).run();
    }

    @Test
    public void fileButtonClickListener_isCalled() {
        mModel.set(FuseboxProperties.POPUP_ATTACH_FILE_CLICKED, mRunnable);

        mPopup.mFileButton.performClick();
        verify(mRunnable).run();
    }

    @Test
    public void driveButtonClickListener_isCalled() {
        mModel.set(FuseboxProperties.POPUP_ATTACH_DRIVE_CLICKED, mRunnable);

        mPopup.mDriveButton.performClick();
        verify(mRunnable).run();
    }

    @Test
    public void tabPickerButtonClickListener_isCalled() {
        mModel.set(FuseboxProperties.POPUP_ATTACH_TAB_PICKER_CLICKED, mRunnable);

        mPopup.mTabButton.performClick();
        verify(mRunnable).run();
    }

    @Test
    public void requestTypeButtonClicked_setsListener() {
        mModel.set(FuseboxProperties.REQUEST_TYPE_BUTTON_CLICKED, mRunnable);
        mViewHolder.requestType.performClick();
        verify(mRunnable).run();
    }

    @Test
    public void updateButtonsVisibility_AndStyling_noParams() {
        configureFusebox(Variant.DEFAULT, AutocompleteRequestType.SEARCH);
        assertEquals(View.GONE, mViewHolder.requestType.getVisibility());
    }

    @Test
    public void updateRequestTypeButton_visibility() {
        mModel.set(FuseboxProperties.REQUEST_TYPE_BUTTON_VISIBLE, false);
        assertEquals(View.GONE, mViewHolder.requestType.getVisibility());

        mModel.set(FuseboxProperties.REQUEST_TYPE_BUTTON_VISIBLE, true);
        assertEquals(View.VISIBLE, mViewHolder.requestType.getVisibility());
    }

    @Test
    public void reanchorViewsForCompactFusebox_compactModeSearch() {
        configureFusebox(Variant.COMPACT, AutocompleteRequestType.SEARCH);

        var lp = (ConstraintLayout.LayoutParams) mViewHolder.plusButton.getLayoutParams();
        assertEquals(R.id.url_bar, lp.topToTop);
        assertEquals(ConstraintSet.UNSET, lp.topToBottom);
        assertEquals(ConstraintSet.UNSET, lp.bottomToBottom);
    }

    @Test
    public void reanchorViewsForCompactFusebox_notCompactMode() {
        configureFusebox(Variant.DEFAULT, AutocompleteRequestType.SEARCH);

        var lp = (ConstraintLayout.LayoutParams) mViewHolder.plusButton.getLayoutParams();
        assertEquals(ConstraintSet.UNSET, lp.topToTop);
        assertEquals(R.id.url_bar, lp.topToBottom);
        assertEquals(ConstraintSet.PARENT_ID, lp.bottomToBottom);
    }

    @Test
    public void reanchorViewsForCompactFusebox_popoverLayoutMode() {
        configureFusebox(Variant.COMPACT, AutocompleteRequestType.SEARCH);

        HistogramWatcher histogramWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        FuseboxMetrics.REANCHOR_VIEWS_DURATION_HISTOGRAM);
        mModel.set(FuseboxProperties.ANCHORING_MODE, AnchoringMode.POPOVER);

        assertEquals(AnchoringMode.POPOVER, mModel.get(FuseboxProperties.ANCHORING_MODE));
        var lp = (ConstraintLayout.LayoutParams) mViewHolder.plusButton.getLayoutParams();
        assertEquals(ConstraintSet.UNSET, lp.topToTop);
        assertEquals(R.id.omnibox_suggestions_dropdown, lp.topToBottom);
        assertEquals(ConstraintSet.PARENT_ID, lp.bottomToBottom);
        histogramWatcher.assertExpected();
    }

    @Test
    public void reanchorViewsForCompactFusebox_deduplicates() {
        HistogramWatcher histogramWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        FuseboxMetrics.REANCHOR_VIEWS_DURATION_HISTOGRAM);
        configureFusebox(Variant.COMPACT, AutocompleteRequestType.SEARCH);

        assertEquals(
                AnchoringMode.TOOLBAR_SINGLE_LINE, mModel.get(FuseboxProperties.ANCHORING_MODE));
        var lp = (ConstraintLayout.LayoutParams) mViewHolder.plusButton.getLayoutParams();
        assertEquals(R.id.url_bar, lp.topToTop);
        assertEquals(ConstraintSet.UNSET, lp.topToBottom);
        assertEquals(ConstraintSet.UNSET, lp.bottomToBottom);
        histogramWatcher.assertExpected();

        // Setting the same anchoring mode maintains singleLine without re-anchoring.
        histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectNoRecords(FuseboxMetrics.REANCHOR_VIEWS_DURATION_HISTOGRAM)
                        .build();
        mModel.set(FuseboxProperties.ANCHORING_MODE, AnchoringMode.TOOLBAR_SINGLE_LINE);
        assertEquals(
                AnchoringMode.TOOLBAR_SINGLE_LINE, mModel.get(FuseboxProperties.ANCHORING_MODE));
        var lpDisabled = (ConstraintLayout.LayoutParams) mViewHolder.plusButton.getLayoutParams();
        assertEquals(R.id.url_bar, lpDisabled.topToTop);
        assertEquals(ConstraintSet.UNSET, lpDisabled.topToBottom);
        assertEquals(ConstraintSet.UNSET, lpDisabled.bottomToBottom);
        histogramWatcher.assertExpected();

        // Transitioning to TOOLBAR_MULTI_LINE updates anchoring mode.
        histogramWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        FuseboxMetrics.REANCHOR_VIEWS_DURATION_HISTOGRAM);
        mModel.set(FuseboxProperties.ANCHORING_MODE, AnchoringMode.TOOLBAR_MULTI_LINE);
        assertEquals(
                AnchoringMode.TOOLBAR_MULTI_LINE, mModel.get(FuseboxProperties.ANCHORING_MODE));
        histogramWatcher.assertExpected();
    }

    @Test
    public void cameraButtonVisibility_setsVisibility() {
        mModel.set(FuseboxProperties.POPUP_ATTACH_CAMERA_VISIBLE, true);
        assertEquals(View.VISIBLE, mPopup.mCameraButton.getVisibility());

        mModel.set(FuseboxProperties.POPUP_ATTACH_CAMERA_VISIBLE, false);
        assertEquals(View.GONE, mPopup.mCameraButton.getVisibility());
    }

    @Test
    public void galleryButtonVisibility_setsVisibility() {
        mModel.set(FuseboxProperties.POPUP_ATTACH_GALLERY_VISIBLE, true);
        assertEquals(View.VISIBLE, mPopup.mGalleryButton.getVisibility());

        mModel.set(FuseboxProperties.POPUP_ATTACH_GALLERY_VISIBLE, false);
        assertEquals(View.GONE, mPopup.mGalleryButton.getVisibility());
    }

    @Test
    public void fileButtonVisibility_setsVisibility() {
        mModel.set(FuseboxProperties.POPUP_ATTACH_FILE_VISIBLE, true);
        assertEquals(View.VISIBLE, mPopup.mFileButton.getVisibility());

        mModel.set(FuseboxProperties.POPUP_ATTACH_FILE_VISIBLE, false);
        assertEquals(View.GONE, mPopup.mFileButton.getVisibility());
    }

    @Test
    public void driveButtonVisibility_setsVisibility() {
        mModel.set(FuseboxProperties.POPUP_ATTACH_DRIVE_VISIBLE, true);
        assertEquals(View.VISIBLE, mPopup.mDriveButton.getVisibility());

        mModel.set(FuseboxProperties.POPUP_ATTACH_DRIVE_VISIBLE, false);
        assertEquals(View.GONE, mPopup.mDriveButton.getVisibility());
    }

    @Test
    public void driveButtonEnabled_setsEnabled() {
        mModel.set(FuseboxProperties.POPUP_ATTACH_DRIVE_ENABLED, true);
        assertTrue(mPopup.mDriveButton.isEnabled());

        mModel.set(FuseboxProperties.POPUP_ATTACH_DRIVE_ENABLED, false);
        assertFalse(mPopup.mDriveButton.isEnabled());
    }

    @Test
    public void attachmentButtonsText_setsText() {
        mModel.set(FuseboxProperties.POPUP_ATTACH_CAMERA_TEXT, "Snap photo");
        mModel.set(FuseboxProperties.POPUP_ATTACH_GALLERY_TEXT, "Photos");
        mModel.set(FuseboxProperties.POPUP_ATTACH_FILE_TEXT, "Documents");
        mModel.set(FuseboxProperties.POPUP_ATTACH_DRIVE_TEXT, "Cloud Drive");

        TextView cameraText = mPopup.mCameraButton.findViewById(R.id.action_text);
        TextView galleryText = mPopup.mGalleryButton.findViewById(R.id.action_text);
        TextView fileText = mPopup.mFileButton.findViewById(R.id.action_text);
        TextView driveText = mPopup.mDriveButton.findViewById(R.id.action_text);

        assertEquals("Snap photo", cameraText.getText());
        assertEquals("Photos", galleryText.getText());
        assertEquals("Documents", fileText.getText());
        assertEquals("Cloud Drive", driveText.getText());
    }

    @Test
    public void attachmentButtonsIcon_setsImageResource() {
        mModel.set(FuseboxProperties.POPUP_ATTACH_CAMERA_ICON, R.drawable.photo_camera_24dp);
        mModel.set(
                FuseboxProperties.POPUP_ATTACH_GALLERY_ICON, R.drawable.add_photo_alternate_24dp);
        mModel.set(FuseboxProperties.POPUP_ATTACH_FILE_ICON, R.drawable.ic_folder_24dp);
        mModel.set(FuseboxProperties.POPUP_ATTACH_DRIVE_ICON, R.drawable.gs_drive_vd_theme_24);

        ImageView cameraIcon = mPopup.mCameraButton.findViewById(R.id.start_icon);
        ImageView galleryIcon = mPopup.mGalleryButton.findViewById(R.id.start_icon);
        ImageView fileIcon = mPopup.mFileButton.findViewById(R.id.start_icon);
        ImageView driveIcon = mPopup.mDriveButton.findViewById(R.id.start_icon);

        assertEquals(
                R.drawable.photo_camera_24dp,
                shadowOf(cameraIcon.getDrawable()).getCreatedFromResId());
        assertEquals(
                R.drawable.add_photo_alternate_24dp,
                shadowOf(galleryIcon.getDrawable()).getCreatedFromResId());
        assertEquals(
                R.drawable.ic_folder_24dp, shadowOf(fileIcon.getDrawable()).getCreatedFromResId());
        assertEquals(
                R.drawable.gs_drive_vd_theme_24,
                shadowOf(driveIcon.getDrawable()).getCreatedFromResId());
    }

    @Test
    public void addCurrentTabButton() {
        mModel.set(FuseboxProperties.POPUP_ATTACH_CURRENT_TAB_VISIBLE, false);
        assertEquals(View.GONE, mPopup.mAddCurrentTab.getVisibility());
        mModel.set(FuseboxProperties.POPUP_ATTACH_CURRENT_TAB_VISIBLE, true);
        assertEquals(View.VISIBLE, mPopup.mAddCurrentTab.getVisibility());

        assertNull(((ImageView) mPopup.mAddCurrentTab.findViewById(R.id.start_icon)).getDrawable());

        Bitmap favicon = UiUtils.createBitmap(/* size= */ 1, Color.RED);
        mModel.set(FuseboxProperties.POPUP_ATTACH_CURRENT_TAB_FAVICON, favicon);
        Drawable faviconDrawable =
                ((ImageView) mPopup.mAddCurrentTab.findViewById(R.id.start_icon)).getDrawable();
        assertTrue(faviconDrawable instanceof BitmapDrawable);
        assertSame(favicon, ((BitmapDrawable) faviconDrawable).getBitmap());

        mModel.set(FuseboxProperties.POPUP_ATTACH_CURRENT_TAB_FAVICON, null);
        Drawable fallbackDrawable =
                ((ImageView) mPopup.mAddCurrentTab.findViewById(R.id.start_icon)).getDrawable();
        assertNotNull(fallbackDrawable);
        assertNotEquals(fallbackDrawable, faviconDrawable);
    }

    @Test
    public void currentTabVisible_abovePlacement_togglesButtonAndTopDivider() {
        FuseboxViewHolder viewHolder =
                createViewHolder(
                        /* isBottomSheet= */ false,
                        /* useCarousel= */ false,
                        /* useScrollableCarousel= */ false,
                        CurrentTabPlacement.ABOVE_ATTACHMENTS);

        mModel.set(FuseboxProperties.POPUP_ATTACH_CURRENT_TAB_VISIBLE, true);
        mBinder.bind(mModel, viewHolder, FuseboxProperties.POPUP_ATTACH_CURRENT_TAB_VISIBLE);
        assertEquals(View.VISIBLE, viewHolder.popup.mAddCurrentTab.getVisibility());
        assertEquals(View.VISIBLE, viewHolder.popup.mCurrentTabTopDivider.getVisibility());

        mModel.set(FuseboxProperties.POPUP_ATTACH_CURRENT_TAB_VISIBLE, false);
        mBinder.bind(mModel, viewHolder, FuseboxProperties.POPUP_ATTACH_CURRENT_TAB_VISIBLE);
        assertEquals(View.GONE, viewHolder.popup.mAddCurrentTab.getVisibility());
        assertEquals(View.GONE, viewHolder.popup.mCurrentTabTopDivider.getVisibility());
    }

    @Test
    public void popupPinnedTools_rendersButtonsInContainer() {
        PopupButtonData tool =
                new PopupButtonData.Builder()
                        .setType(PopupButtonType.TOOL)
                        .setText("pinned tool")
                        .build();

        mModel.set(FuseboxProperties.POPUP_PINNED_TOOL_BUTTON_DATA_LIST, List.of(tool));
        assertEquals(View.VISIBLE, mPopup.mPinnedToolsContainer.getVisibility());
        assertEquals(1, mPopup.mPinnedToolsContainer.getChildCount());
        TextView text = mPopup.mPinnedToolsContainer.getChildAt(0).findViewById(R.id.action_text);
        assertEquals("pinned tool", text.getText());

        mModel.set(FuseboxProperties.POPUP_PINNED_TOOL_BUTTON_DATA_LIST, List.of());
        assertEquals(View.GONE, mPopup.mPinnedToolsContainer.getVisibility());
        assertEquals(0, mPopup.mPinnedToolsContainer.getChildCount());
    }

    @Test
    public void popupPinnedSectionDividersVisibility_setsVisibility() {
        mModel.set(FuseboxProperties.POPUP_PINNED_SECTION_TOP_DIVIDER_VISIBLE, true);
        assertEquals(View.VISIBLE, mPopup.mPinnedSectionTopDivider.getVisibility());
        mModel.set(FuseboxProperties.POPUP_PINNED_SECTION_TOP_DIVIDER_VISIBLE, false);
        assertEquals(View.GONE, mPopup.mPinnedSectionTopDivider.getVisibility());

        mModel.set(FuseboxProperties.POPUP_PINNED_SECTION_BOTTOM_DIVIDER_VISIBLE, true);
        assertEquals(View.VISIBLE, mPopup.mPinnedSectionBottomDivider.getVisibility());
        mModel.set(FuseboxProperties.POPUP_PINNED_SECTION_BOTTOM_DIVIDER_VISIBLE, false);
        assertEquals(View.GONE, mPopup.mPinnedSectionBottomDivider.getVisibility());
    }

    @Test
    public void testCurrentTabButtonEnabled() {
        mModel.set(FuseboxProperties.POPUP_ATTACH_CURRENT_TAB_ENABLED, true);
        assertTrue(mViewHolder.popup.mAddCurrentTab.isEnabled());
        mModel.set(FuseboxProperties.POPUP_ATTACH_CURRENT_TAB_ENABLED, false);
        assertFalse(mViewHolder.popup.mAddCurrentTab.isEnabled());
    }

    @Test
    public void testCurrentTabButtonEnabled_withFavicon() {
        Bitmap favicon = UiUtils.createBitmap(/* size= */ 1, Color.RED);
        mModel.set(FuseboxProperties.POPUP_ATTACH_CURRENT_TAB_FAVICON, favicon);

        mModel.set(FuseboxProperties.POPUP_ATTACH_CURRENT_TAB_ENABLED, true);
        assertTrue(mViewHolder.popup.mAddCurrentTab.isEnabled());

        mModel.set(FuseboxProperties.POPUP_ATTACH_CURRENT_TAB_ENABLED, false);
        assertFalse(mViewHolder.popup.mAddCurrentTab.isEnabled());
    }

    @Test
    public void requestTypeDrawable() {
        mModel.set(FuseboxProperties.REQUEST_TYPE_BUTTON_ICON_ID, IconResourceIds.BANANA);
        assertStartDrawable(R.drawable.create_image_24dp);
        assertNull(mViewHolder.requestType.getCompoundDrawablesRelative()[1]);
        Drawable endDrawable = mViewHolder.requestType.getCompoundDrawablesRelative()[2];
        assertNotNull(endDrawable);
        assertEquals(
                R.drawable.material_ic_close_24dp, shadowOf(endDrawable).getCreatedFromResId());
        assertNull(mViewHolder.requestType.getCompoundDrawablesRelative()[3]);

        mModel.set(FuseboxProperties.REQUEST_TYPE_BUTTON_ICON_ID, IconResourceIds.IMAGE_CREATE);
        assertStartDrawable(R.drawable.image_create_24dp);
        assertNull(mViewHolder.requestType.getCompoundDrawablesRelative()[1]);
        assertNotNull(mViewHolder.requestType.getCompoundDrawablesRelative()[2]);
        assertNull(mViewHolder.requestType.getCompoundDrawablesRelative()[3]);

        mModel.set(
                FuseboxProperties.REQUEST_TYPE_BUTTON_ICON_ID,
                IconResourceIds.SEARCH_LOUPE_WITH_SPARKLE);
        assertStartDrawable(R.drawable.search_spark_black_24dp);
        assertNull(mViewHolder.requestType.getCompoundDrawablesRelative()[1]);
        assertNotNull(mViewHolder.requestType.getCompoundDrawablesRelative()[2]);
        assertNull(mViewHolder.requestType.getCompoundDrawablesRelative()[3]);

        mModel.set(FuseboxProperties.REQUEST_TYPE_BUTTON_ICON_ID, IconResourceIds.TRAVEL_EXPLORE);
        assertStartDrawable(R.drawable.travel_explore_24dp);
        assertNotNull(mViewHolder.requestType.getCompoundDrawablesRelative()[2]);

        mModel.set(FuseboxProperties.REQUEST_TYPE_BUTTON_ICON_ID, IconResourceIds.DRAFT_SPARK);
        assertStartDrawable(R.drawable.draft_spark_24dp);
        assertNotNull(mViewHolder.requestType.getCompoundDrawablesRelative()[2]);

        mModel.set(
                FuseboxProperties.REQUEST_TYPE_BUTTON_ICON_ID,
                FuseboxIconUtils.UNSPECIFIED_ICON_RESOURCE_ID);
        assertNull(mViewHolder.requestType.getCompoundDrawablesRelative()[0]);
        assertNotNull(mViewHolder.requestType.getCompoundDrawablesRelative()[2]);
    }

    @Test
    public void modelButtonClickListener_isCalled() {
        mModel.set(
                FuseboxProperties.POPUP_MODEL_BUTTON_DATA_LIST,
                List.of(
                        new PopupButtonData.Builder()
                                .setType(PopupButtonType.MODEL)
                                .setOnClicked(mOnClickCallback)
                                .build()));

        getDynamicButton(0).performClick();
        verify(mOnClickCallback).onResult(any());
    }

    @Test
    public void headersText_setsText() {
        mModel.set(FuseboxProperties.POPUP_TOOL_HEADER_TEXT, "Custom Tool Header");
        assertEquals("Custom Tool Header", mPopup.mToolsHeader.getText());

        mModel.set(FuseboxProperties.POPUP_MODEL_HEADER_TEXT, "Custom Model Header");
        assertEquals("Custom Model Header", mPopup.mModelsHeader.getText());
    }

    @Test
    public void dividersAndHeadersVisibility_setsVisibility() {
        mModel.set(FuseboxProperties.POPUP_TOOL_DIVIDER_VISIBLE, true);
        assertEquals(View.VISIBLE, mPopup.mToolsDivider.getVisibility());
        mModel.set(FuseboxProperties.POPUP_TOOL_DIVIDER_VISIBLE, false);
        assertEquals(View.GONE, mPopup.mToolsDivider.getVisibility());

        mModel.set(FuseboxProperties.POPUP_TOOL_HEADER_VISIBLE, true);
        assertEquals(View.VISIBLE, mPopup.mToolsHeader.getVisibility());
        mModel.set(FuseboxProperties.POPUP_TOOL_HEADER_VISIBLE, false);
        assertEquals(View.GONE, mPopup.mToolsHeader.getVisibility());

        mModel.set(FuseboxProperties.POPUP_MODEL_DIVIDER_VISIBLE, true);
        assertEquals(View.VISIBLE, mPopup.mModelsDivider.getVisibility());
        mModel.set(FuseboxProperties.POPUP_MODEL_DIVIDER_VISIBLE, false);
        assertEquals(View.GONE, mPopup.mModelsDivider.getVisibility());

        mModel.set(FuseboxProperties.POPUP_MODEL_HEADER_VISIBLE, true);
        assertEquals(View.VISIBLE, mPopup.mModelsHeader.getVisibility());
        mModel.set(FuseboxProperties.POPUP_MODEL_HEADER_VISIBLE, false);
        assertEquals(View.GONE, mPopup.mModelsHeader.getVisibility());
    }

    @Test
    public void modelButtonEnabled_setsEnabled() {
        mModel.set(
                FuseboxProperties.POPUP_MODEL_BUTTON_DATA_LIST,
                List.of(
                        new PopupButtonData.Builder()
                                .setType(PopupButtonType.MODEL)
                                .setEnabled(true)
                                .build()));
        assertTrue(getDynamicButton(0).isEnabled());

        mModel.set(
                FuseboxProperties.POPUP_MODEL_BUTTON_DATA_LIST,
                List.of(
                        new PopupButtonData.Builder()
                                .setType(PopupButtonType.MODEL)
                                .setEnabled(false)
                                .build()));
        assertFalse(getDynamicButton(0).isEnabled());
    }

    @Test
    public void modelButtonA11y_setsContentDescription() {
        Resources res = mActivityController.get().getResources();
        mModel.set(
                FuseboxProperties.POPUP_MODEL_BUTTON_DATA_LIST,
                List.of(
                        new PopupButtonData.Builder()
                                .setText("custom model")
                                .setType(PopupButtonType.MODEL)
                                .setSelected(true)
                                .build()));
        assertEquals(
                res.getString(R.string.acc_fusebox_popup_button_selected, "custom model"),
                getDynamicButton(0).getContentDescription());

        mModel.set(
                FuseboxProperties.POPUP_MODEL_BUTTON_DATA_LIST,
                List.of(
                        new PopupButtonData.Builder()
                                .setText("custom model")
                                .setType(PopupButtonType.MODEL)
                                .setSelected(false)
                                .build()));
        assertEquals("custom model", getDynamicButton(0).getContentDescription());
    }

    @Test
    public void sendButtonA11y_setsContentDescription() {
        mModel.set(FuseboxProperties.NAVIGATE_BUTTON_CONTENT_DESCRIPTION, "test a11y text");
        assertEquals("test a11y text", mViewHolder.navigateButton.getContentDescription());
    }

    @Test
    public void modelSelectionDrawables() {
        PopupButtonData selectedData =
                new PopupButtonData.Builder()
                        .setType(PopupButtonType.MODEL)
                        .setSelected(true)
                        .build();
        PopupButtonData notSelectedData =
                new PopupButtonData.Builder()
                        .setType(PopupButtonType.MODEL)
                        .setSelected(false)
                        .build();
        mModel.set(
                FuseboxProperties.POPUP_MODEL_BUTTON_DATA_LIST,
                List.of(notSelectedData, notSelectedData));
        assertEndIconSelected(getDynamicButton(0), /* selected= */ false);
        assertEndIconSelected(getDynamicButton(1), /* selected= */ false);

        mModel.set(
                FuseboxProperties.POPUP_MODEL_BUTTON_DATA_LIST,
                List.of(selectedData, notSelectedData));
        assertEndIconSelected(getDynamicButton(0), /* selected= */ true);
        assertEndIconSelected(getDynamicButton(1), /* selected= */ false);

        mModel.set(
                FuseboxProperties.POPUP_MODEL_BUTTON_DATA_LIST,
                List.of(notSelectedData, selectedData));
        assertEndIconSelected(getDynamicButton(0), /* selected= */ false);
        assertEndIconSelected(getDynamicButton(1), /* selected= */ true);
    }

    @Test
    public void modelButtonText_setsText() {
        mModel.set(
                FuseboxProperties.POPUP_MODEL_BUTTON_DATA_LIST,
                List.of(
                        new PopupButtonData.Builder()
                                .setType(PopupButtonType.MODEL)
                                .setText("custom text")
                                .build()));
        View buttonView = getDynamicButton(0);
        TextView textView = buttonView.findViewById(R.id.action_text);
        assertEquals("custom text", textView.getText());
    }

    @Test
    public void modelButtonIcon_setsIcon() {
        PopupButtonData buttonData =
                new PopupButtonData.Builder()
                        .setType(PopupButtonType.MODEL)
                        .setIconId(IconResourceIds.AUTORENEW)
                        .build();
        mModel.set(FuseboxProperties.POPUP_MODEL_BUTTON_DATA_LIST, List.of(buttonData));
        assertNotNull(
                ((ImageView) getDynamicButton(0).findViewById(R.id.start_icon)).getDrawable());
    }

    @Test
    public void modelButtonCount_removesExcessButtons() {
        PopupButtonData data1 =
                new PopupButtonData.Builder().setType(PopupButtonType.MODEL).build();
        PopupButtonData data2 =
                new PopupButtonData.Builder().setType(PopupButtonType.MODEL).build();

        mModel.set(FuseboxProperties.POPUP_MODEL_BUTTON_DATA_LIST, List.of(data1, data2));
        ViewGroup group = mPopup.mAccordionContainer;
        int headerIndex = group.indexOfChild(mPopup.mModelsHeader);
        assertEquals(2, group.getChildCount() - (headerIndex + 1));
        assertEquals(6, mPopup.mListAttachmentButtons.size());
        assertEquals(2, mPopup.mDynamicThemedButtons.size());

        mModel.set(FuseboxProperties.POPUP_MODEL_BUTTON_DATA_LIST, List.of(data1));
        assertEquals(1, group.getChildCount() - (headerIndex + 1));
        assertEquals(6, mPopup.mListAttachmentButtons.size());
        assertEquals(1, mPopup.mDynamicThemedButtons.size());
    }

    @Test
    public void toolButtonCount_removesExcessButtons() {
        PopupButtonData data1 = new PopupButtonData.Builder().setType(PopupButtonType.TOOL).build();
        PopupButtonData data2 = new PopupButtonData.Builder().setType(PopupButtonType.TOOL).build();

        mModel.set(FuseboxProperties.POPUP_TOOL_BUTTON_DATA_LIST, List.of(data1, data2));
        ViewGroup group = mPopup.mAccordionContainer;
        int headerIndex = group.indexOfChild(mPopup.mToolsHeader);
        int dividerIndex = group.indexOfChild(mPopup.mModelsDivider);
        assertEquals(2, dividerIndex - (headerIndex + 1));

        mModel.set(FuseboxProperties.POPUP_TOOL_BUTTON_DATA_LIST, List.of(data1));
        dividerIndex = group.indexOfChild(mPopup.mModelsDivider);
        assertEquals(1, dividerIndex - (headerIndex + 1));
    }

    @Test
    public void toolButtonText_setsText() {
        mModel.set(
                FuseboxProperties.POPUP_TOOL_BUTTON_DATA_LIST,
                List.of(
                        new PopupButtonData.Builder()
                                .setType(PopupButtonType.TOOL)
                                .setText("custom tool text")
                                .build()));
        View buttonView = getDynamicToolButton(0);
        TextView textView = buttonView.findViewById(R.id.action_text);
        assertEquals("custom tool text", textView.getText());
    }

    @Test
    public void toolButtonHighlighted_togglesHighlight() {
        PopupButtonData.Builder builder =
                new PopupButtonData.Builder().setType(PopupButtonType.TOOL);

        mModel.set(
                FuseboxProperties.POPUP_TOOL_BUTTON_DATA_LIST,
                List.of(builder.setHighlighted(true).build()));
        assertTrue(ViewHighlighterTestUtils.checkHighlightOn(getDynamicToolButton(0)));

        mModel.set(
                FuseboxProperties.POPUP_TOOL_BUTTON_DATA_LIST,
                List.of(builder.setHighlighted(false).build()));
        assertTrue(ViewHighlighterTestUtils.checkHighlightOff(getDynamicToolButton(0)));
    }

    @Test
    public void toolButtonHighlighted_restoredOnPopupReopen() {
        Activity activity = mActivityController.get();
        FrameLayout popupHost = new FrameLayout(activity);
        activity.setContentView(popupHost);
        View button = attachPopupWithHighlightedTool(popupHost);
        assertTrue(ViewHighlighterTestUtils.checkHighlightOn(button));

        mModel.set(FuseboxProperties.POPUP_STATE, PopupState.HIDDEN);
        popupHost.removeView(mPopup.mScrollView);
        assertTrue(ViewHighlighterTestUtils.checkHighlightOff(button));

        View reusedButton = attachPopupWithHighlightedTool(popupHost);
        assertSame(button, reusedButton);
        assertTrue(ViewHighlighterTestUtils.checkHighlightOn(reusedButton));
        // A pulse can still report that it is running after its overlay was removed.
        assertEquals(Boolean.TRUE, reusedButton.getTag(R.id.highlight_drawable_overlay_added));
    }

    @Test
    public void pinnedToolButtonHighlighted_clearedOnPopupHidden() {
        mModel.set(
                FuseboxProperties.POPUP_PINNED_TOOL_BUTTON_DATA_LIST,
                List.of(createHighlightedTool()));
        mModel.set(FuseboxProperties.POPUP_STATE, PopupState.BOTTOM);
        View buttonView = mPopup.mPinnedToolsContainer.getChildAt(0);
        assertTrue(ViewHighlighterTestUtils.checkHighlightOn(buttonView));

        mModel.set(FuseboxProperties.POPUP_STATE, PopupState.HIDDEN);
        assertTrue(ViewHighlighterTestUtils.checkHighlightOff(buttonView));
    }

    @Test
    public void toolButtonIcon_setsIcon() {
        PopupButtonData buttonData =
                new PopupButtonData.Builder()
                        .setType(PopupButtonType.TOOL)
                        .setIconId(IconResourceIds.BANANA)
                        .build();
        mModel.set(FuseboxProperties.POPUP_TOOL_BUTTON_DATA_LIST, List.of(buttonData));
        assertNotNull(
                ((ImageView) getDynamicToolButton(0).findViewById(R.id.start_icon)).getDrawable());
    }

    @Test
    public void toolButtonIcon_tintsMonochromeOnly() {
        PopupButtonData multiColorTool =
                new PopupButtonData.Builder()
                        .setType(PopupButtonType.TOOL)
                        .setIconId(IconResourceIds.BANANA)
                        .build();
        PopupButtonData monochromeTool =
                new PopupButtonData.Builder()
                        .setType(PopupButtonType.TOOL)
                        .setIconId(IconResourceIds.IMAGE_CREATE)
                        .build();
        mModel.set(
                FuseboxProperties.POPUP_TOOL_BUTTON_DATA_LIST,
                List.of(multiColorTool, monochromeTool));

        View multiColorButton = getDynamicToolButton(0);
        ImageView multiColorIcon = multiColorButton.findViewById(R.id.start_icon);
        assertNull(multiColorIcon.getImageTintList());
        assertFalse(mPopup.mDynamicThemedButtons.contains(multiColorButton));

        View monochromeButton = getDynamicToolButton(1);
        ImageView monochromeIcon = monochromeButton.findViewById(R.id.start_icon);
        assertNotNull(monochromeIcon.getImageTintList());
        assertTrue(mPopup.mDynamicThemedButtons.contains(monochromeButton));
    }

    @Test
    public void modelButtonIcon_acute_setsIcon() {
        PopupButtonData buttonData =
                new PopupButtonData.Builder()
                        .setType(PopupButtonType.MODEL)
                        .setIconId(IconResourceIds.ACUTE)
                        .build();
        mModel.set(FuseboxProperties.POPUP_MODEL_BUTTON_DATA_LIST, List.of(buttonData));
        assertNotNull(
                ((ImageView) getDynamicButton(0).findViewById(R.id.start_icon)).getDrawable());
    }

    @Test
    @EnableFeatures(OmniboxFeatureList.OMNIBOX_FUSEBOX_NATIVE_ICONS)
    public void toolButtonIcon_multiColorNativeIcon_isNotTinted() {
        stubNativeIcon(/* isMultiColor= */ true);

        ImageView icon = showToolButton(IconResourceIds.TRAVEL_EXPLORE);

        assertShowsNativeIcon(icon.getDrawable());
        assertNull(icon.getImageTintList());
        assertFalse(mPopup.mDynamicThemedButtons.contains(getDynamicToolButton(0)));
    }

    @Test
    @EnableFeatures(OmniboxFeatureList.OMNIBOX_FUSEBOX_NATIVE_ICONS)
    public void toolButtonIcon_monochromeNativeIcon_isTinted() {
        stubNativeIcon(/* isMultiColor= */ false);

        // The native icon's color mode wins over the one of the built-in drawable.
        ImageView icon = showToolButton(IconResourceIds.BANANA);

        assertShowsNativeIcon(icon.getDrawable());
        assertNotNull(icon.getImageTintList());
        assertTrue(mPopup.mDynamicThemedButtons.contains(getDynamicToolButton(0)));
    }

    @Test
    @EnableFeatures(OmniboxFeatureList.OMNIBOX_FUSEBOX_NATIVE_ICONS)
    public void requestTypeDrawable_usesNativeIcon() {
        stubNativeIcon(/* isMultiColor= */ false);

        mModel.set(FuseboxProperties.REQUEST_TYPE_BUTTON_ICON_ID, IconResourceIds.BANANA);

        Drawable startDrawable = mViewHolder.requestType.getCompoundDrawablesRelative()[0];
        assertShowsNativeIcon(startDrawable);
        Resources res = mViewHolder.parentView.getResources();
        int sizePx = res.getDimensionPixelSize(R.dimen.fusebox_button_icon_size);
        assertEquals(new Rect(0, 0, sizePx, sizePx), startDrawable.getBounds());
        verify(mIconBridgeJni).getIcon(any(), eq(IconResourceIds.BANANA), eq(sizePx));
    }

    @Test
    @DisableFeatures(OmniboxFeatureList.OMNIBOX_FUSEBOX_NATIVE_ICONS)
    public void toolButtonIcon_flagOff_usesBundledDrawable() {
        mResourceProvider.onNativeInitialized();

        ImageView icon = showToolButton(IconResourceIds.TRAVEL_EXPLORE);

        assertEquals(
                R.drawable.travel_explore_24dp, shadowOf(icon.getDrawable()).getCreatedFromResId());
        verify(mIconBridgeJni, never()).getIcon(any(), anyInt(), anyInt());
    }

    @Test
    @EnableFeatures(OmniboxFeatureList.OMNIBOX_FUSEBOX_NATIVE_ICONS)
    public void toolButtonIcon_flagOn_nativeMissFallsBackToBundledDrawable() {
        mResourceProvider.onNativeInitialized();

        ImageView icon = showToolButton(IconResourceIds.TRAVEL_EXPLORE);

        assertEquals(
                R.drawable.travel_explore_24dp, shadowOf(icon.getDrawable()).getCreatedFromResId());
        verify(mIconBridgeJni).getIcon(any(), eq(IconResourceIds.TRAVEL_EXPLORE), anyInt());
    }

    @Test
    @EnableFeatures(OmniboxFeatureList.OMNIBOX_FUSEBOX_NATIVE_ICONS)
    public void requestTypeDrawable_refreshesWhenShownAfterNativeIconsLoad() {
        mModel.set(FuseboxProperties.REQUEST_TYPE_BUTTON_ICON_ID, IconResourceIds.BANANA);
        assertStartDrawable(R.drawable.create_image_24dp);

        stubNativeIcon(/* isMultiColor= */ false);
        mModel.set(FuseboxProperties.REQUEST_TYPE_BUTTON_VISIBLE, true);

        assertShowsNativeIcon(mViewHolder.requestType.getCompoundDrawablesRelative()[0]);
    }

    @Test
    @EnableFeatures(OmniboxFeatureList.OMNIBOX_FUSEBOX_NATIVE_ICONS)
    public void requestTypeDrawable_unspecifiedIconId_skipsNativeIcons() {
        mModel.set(FuseboxProperties.REQUEST_TYPE_BUTTON_ICON_ID, IconResourceIds.BANANA);
        mResourceProvider.onNativeInitialized();

        mModel.set(
                FuseboxProperties.REQUEST_TYPE_BUTTON_ICON_ID,
                FuseboxIconUtils.UNSPECIFIED_ICON_RESOURCE_ID);

        assertNull(mViewHolder.requestType.getCompoundDrawablesRelative()[0]);
        verify(mIconBridgeJni, never()).getIcon(any(), anyInt(), anyInt());
    }

    @Test
    public void toolSelectionDrawables() {
        PopupButtonData selectedData =
                new PopupButtonData.Builder()
                        .setType(PopupButtonType.TOOL)
                        .setSelected(true)
                        .build();
        PopupButtonData notSelectedData =
                new PopupButtonData.Builder()
                        .setType(PopupButtonType.TOOL)
                        .setSelected(false)
                        .build();
        mModel.set(
                FuseboxProperties.POPUP_TOOL_BUTTON_DATA_LIST,
                List.of(notSelectedData, notSelectedData));
        assertEndIconSelected(getDynamicToolButton(0), /* selected= */ false);
        assertEndIconSelected(getDynamicToolButton(1), /* selected= */ false);

        mModel.set(
                FuseboxProperties.POPUP_TOOL_BUTTON_DATA_LIST,
                List.of(selectedData, notSelectedData));
        assertEndIconSelected(getDynamicToolButton(0), /* selected= */ true);
        assertEndIconSelected(getDynamicToolButton(1), /* selected= */ false);
    }

    @Test
    public void toolButtonA11y_setsContentDescription() {
        Resources res = mActivityController.get().getResources();
        mModel.set(
                FuseboxProperties.POPUP_TOOL_BUTTON_DATA_LIST,
                List.of(
                        new PopupButtonData.Builder()
                                .setText("custom tool")
                                .setType(PopupButtonType.TOOL)
                                .setSelected(true)
                                .build()));
        assertEquals(
                res.getString(R.string.acc_fusebox_popup_button_selected, "custom tool"),
                getDynamicToolButton(0).getContentDescription());

        mModel.set(
                FuseboxProperties.POPUP_TOOL_BUTTON_DATA_LIST,
                List.of(
                        new PopupButtonData.Builder()
                                .setText("custom tool")
                                .setType(PopupButtonType.TOOL)
                                .setSelected(false)
                                .build()));
        assertEquals("custom tool", getDynamicToolButton(0).getContentDescription());

        String expectedWithSubtext =
                res.getString(
                        R.string.acc_fusebox_popup_text_with_subtext,
                        "custom tool",
                        "custom subtext");
        mModel.set(
                FuseboxProperties.POPUP_TOOL_BUTTON_DATA_LIST,
                List.of(
                        new PopupButtonData.Builder()
                                .setText("custom tool")
                                .setSubtext("custom subtext")
                                .setType(PopupButtonType.TOOL)
                                .setSelected(false)
                                .build()));
        assertEquals(expectedWithSubtext, getDynamicToolButton(0).getContentDescription());

        mModel.set(
                FuseboxProperties.POPUP_TOOL_BUTTON_DATA_LIST,
                List.of(
                        new PopupButtonData.Builder()
                                .setText("custom tool")
                                .setSubtext("custom subtext")
                                .setType(PopupButtonType.TOOL)
                                .setSelected(true)
                                .build()));
        assertEquals(
                res.getString(R.string.acc_fusebox_popup_button_selected, expectedWithSubtext),
                getDynamicToolButton(0).getContentDescription());
    }

    @Test
    public void toolButtonTooltip_setsTooltipText() {
        mModel.set(
                FuseboxProperties.POPUP_TOOL_BUTTON_DATA_LIST,
                List.of(
                        new PopupButtonData.Builder()
                                .setType(PopupButtonType.TOOL)
                                .setTooltip("custom tooltip")
                                .build()));
        assertEquals("custom tooltip", getDynamicToolButton(0).getTooltipText());

        mModel.set(
                FuseboxProperties.POPUP_TOOL_BUTTON_DATA_LIST,
                List.of(
                        new PopupButtonData.Builder()
                                .setType(PopupButtonType.TOOL)
                                .setTooltip("")
                                .build()));
        assertNull(getDynamicToolButton(0).getTooltipText());
    }

    @Test
    public void recentTabsDividersAndHeadersVisibility_setsVisibility() {
        mModel.set(FuseboxProperties.POPUP_RECENT_TABS_DIVIDER_VISIBLE, true);
        assertEquals(View.VISIBLE, mPopup.mRecentTabsDivider.getVisibility());
        mModel.set(FuseboxProperties.POPUP_RECENT_TABS_DIVIDER_VISIBLE, false);
        assertEquals(View.GONE, mPopup.mRecentTabsDivider.getVisibility());

        mModel.set(FuseboxProperties.POPUP_RECENT_TABS_HEADER_VISIBLE, true);
        assertEquals(View.VISIBLE, mPopup.mRecentTabsHeader.getVisibility());
        mModel.set(FuseboxProperties.POPUP_RECENT_TABS_HEADER_VISIBLE, false);
        assertEquals(View.GONE, mPopup.mRecentTabsHeader.getVisibility());
    }

    @Test
    public void recentTabsCount_removesExcessButtons() {
        PopupButtonData data1 =
                new PopupButtonData.Builder().setType(PopupButtonType.RECENT_TAB).build();
        PopupButtonData data2 =
                new PopupButtonData.Builder().setType(PopupButtonType.RECENT_TAB).build();

        mModel.set(FuseboxProperties.POPUP_RECENT_TABS_BUTTON_DATA_LIST, List.of(data1, data2));
        assertEquals(2, mPopup.mRecentTabsContainer.getChildCount());

        mModel.set(FuseboxProperties.POPUP_RECENT_TABS_BUTTON_DATA_LIST, List.of(data1));
        assertEquals(1, mPopup.mRecentTabsContainer.getChildCount());
    }

    @Test
    public void recentTabsBinding_truncationAndFavicon() {
        Bitmap favicon = UiUtils.createBitmap(/* size= */ 1, Color.BLUE);
        PopupButtonData data =
                new PopupButtonData.Builder()
                        .setType(PopupButtonType.RECENT_TAB)
                        .setText("very long tab title")
                        .setFavicon(favicon)
                        .build();

        mModel.set(FuseboxProperties.POPUP_RECENT_TABS_BUTTON_DATA_LIST, List.of(data));
        View buttonView = mPopup.mRecentTabsContainer.getChildAt(0);
        TextView textView = buttonView.findViewById(R.id.action_text);
        ImageView imageView = buttonView.findViewById(R.id.start_icon);

        assertEquals("very long tab title", textView.getText());
        assertEquals(1, textView.getMaxLines());
        assertEquals(TextUtils.TruncateAt.END, textView.getEllipsize());
        assertNotNull(imageView.getDrawable());
    }

    @Test
    public void listItems_truncateAfterTwoLines() {
        PopupButtonData tool =
                new PopupButtonData.Builder()
                        .setType(PopupButtonType.TOOL)
                        .setText("pinned tool")
                        .build();
        mModel.set(FuseboxProperties.POPUP_PINNED_TOOL_BUTTON_DATA_LIST, List.of(tool));

        TextView staticRowText = mPopup.mMoreOptionsButton.findViewById(R.id.action_text);
        TextView dynamicRowText =
                mPopup.mPinnedToolsContainer.getChildAt(0).findViewById(R.id.action_text);
        for (TextView text : List.of(staticRowText, dynamicRowText)) {
            assertEquals(2, text.getMaxLines());
            assertEquals(TextUtils.TruncateAt.END, text.getEllipsize());
        }
    }

    @Test
    public void recentTabsEnabled_withFavicon() {
        Bitmap favicon = UiUtils.createBitmap(/* size= */ 1, Color.BLUE);
        PopupButtonData dataWithFavicon =
                new PopupButtonData.Builder()
                        .setType(PopupButtonType.RECENT_TAB)
                        .setFavicon(favicon)
                        .build();
        PopupButtonData dataWithoutFavicon =
                new PopupButtonData.Builder().setType(PopupButtonType.RECENT_TAB).build();
        mModel.set(
                FuseboxProperties.POPUP_RECENT_TABS_BUTTON_DATA_LIST,
                List.of(dataWithFavicon, dataWithoutFavicon));

        View childWithFavicon = mPopup.mRecentTabsContainer.getChildAt(0);
        View childWithoutFavicon = mPopup.mRecentTabsContainer.getChildAt(1);
        ImageView imageWithFavicon = childWithFavicon.findViewById(R.id.start_icon);
        ImageView imageWithoutFavicon = childWithoutFavicon.findViewById(R.id.start_icon);

        mModel.set(FuseboxProperties.POPUP_RECENT_TABS_ENABLED, true);
        assertTrue(mPopup.mRecentTabsContainer.getChildAt(0).isEnabled());
        assertTrue(mPopup.mRecentTabsContainer.getChildAt(1).isEnabled());
        assertNotNull(imageWithFavicon.getDrawable().getColorFilter());
        assertNull(imageWithoutFavicon.getDrawable().getColorFilter());

        // Toggle disabled:
        mModel.set(FuseboxProperties.POPUP_RECENT_TABS_ENABLED, false);
        assertFalse(childWithFavicon.isEnabled());
        assertFalse(childWithoutFavicon.isEnabled());
        assertNotNull(imageWithFavicon.getDrawable().getColorFilter());
        assertNull(imageWithoutFavicon.getDrawable().getColorFilter());
    }


    private static void assertEndIconSelected(View button, boolean selected) {
        ImageView endIcon = button.findViewById(R.id.end_icon);
        if (selected) {
            assertEquals(View.VISIBLE, endIcon.getVisibility());
            assertNotNull(endIcon.getDrawable());
        } else {
            assertTrue(endIcon.getVisibility() == View.GONE || endIcon.getDrawable() == null);
        }
    }

    @Test
    public void horizontalAttachments_applyStatefulColors() {
        PropertyModel model = createBottomSheetModel();
        FuseboxViewHolder viewHolder = createBottomSheetViewHolder();
        mBinder.bind(model, viewHolder, FuseboxProperties.COLOR_SCHEME);

        View currentTabButton = viewHolder.popup.mAddCurrentTab;
        View iconBackground = currentTabButton.findViewById(R.id.start_icon_background);
        assertNotNull(iconBackground);

        ColorStateList bgTint = iconBackground.getBackgroundTintList();
        assertNotNull(bgTint);
        assertTrue(bgTint.isStateful());

        TextView textView = currentTabButton.findViewById(R.id.action_text);
        ColorStateList textColors = textView.getTextColors();
        assertNotNull(textColors);
        assertTrue(textColors.isStateful());
    }

    @Test
    public void popupIconTint_plusMenuUsesSecondaryTint() {
        Activity activity = mActivityController.get();
        ColorStateList secondaryTint =
                ChromeColors.getSecondaryIconTint(activity, /* forceLightIconTint= */ false);

        ImageView tabIcon = mPopup.mTabButton.findViewById(R.id.start_icon);
        assertEquals(secondaryTint, tabIcon.getImageTintList());

        addModelButton();
        ImageView dynamicIcon = getDynamicButton(0).findViewById(R.id.start_icon);
        assertEquals(secondaryTint, dynamicIcon.getImageTintList());
    }

    @Test
    public void popupIconTint_bottomSheetUsesPrimaryTint() {
        PropertyModel model = createBottomSheetModel();
        FuseboxViewHolder viewHolder = createBottomSheetViewHolder();
        mBinder.bind(model, viewHolder, FuseboxProperties.COLOR_SCHEME);

        ColorStateList primaryTint =
                ChromeColors.getPrimaryIconTint(
                        mActivityController.get(), /* isIncognito= */ false);
        ImageView tabIcon = viewHolder.popup.mTabButton.findViewById(R.id.start_icon);
        assertEquals(primaryTint, tabIcon.getImageTintList());

        addModelButton(model, viewHolder);
        ImageView dynamicIcon = getDynamicButton(viewHolder.popup, 0).findViewById(R.id.start_icon);
        assertEquals(primaryTint, dynamicIcon.getImageTintList());
    }

    @Test
    @DisableFeatures(OmniboxFeatureList.OMNIBOX_FUSEBOX_POPUP_VARIATIONS)
    public void popupIconSize_plusMenuUses20dp() {
        Resources res = mActivityController.get().getResources();
        int expectedSize = res.getDimensionPixelSize(R.dimen.fusebox_popup_item_icon_size);

        ImageView tabIcon = mPopup.mTabButton.findViewById(R.id.start_icon);
        ViewGroup.LayoutParams layoutParams = tabIcon.getLayoutParams();
        assertEquals(expectedSize, layoutParams.width);
        assertEquals(expectedSize, layoutParams.height);

        ImageView fileIcon = mPopup.mFileButton.findViewById(R.id.start_icon);
        ViewGroup.LayoutParams fileLayoutParams = fileIcon.getLayoutParams();
        assertEquals(expectedSize, fileLayoutParams.width);
        assertEquals(expectedSize, fileLayoutParams.height);

        addModelButton();
        ImageView dynamicIcon = getDynamicButton(0).findViewById(R.id.start_icon);
        ViewGroup.LayoutParams dynamicLayoutParams = dynamicIcon.getLayoutParams();
        assertEquals(expectedSize, dynamicLayoutParams.width);
        assertEquals(expectedSize, dynamicLayoutParams.height);
    }

    @Test
    @EnableFeatures(OmniboxFeatureList.OMNIBOX_FUSEBOX_POPUP_VARIATIONS)
    public void popupIconSize_variationsEnabled_plusMenuUses24dp() {
        Resources res = mActivityController.get().getResources();
        int expectedSize = res.getDimensionPixelSize(R.dimen.fusebox_popup_item_large_icon_size);

        ImageView tabIcon = mPopup.mTabButton.findViewById(R.id.start_icon);
        assertEquals(expectedSize, tabIcon.getLayoutParams().width);
        assertEquals(expectedSize, tabIcon.getLayoutParams().height);

        addModelButton();
        ImageView dynamicIcon = getDynamicButton(0).findViewById(R.id.start_icon);
        assertEquals(expectedSize, dynamicIcon.getLayoutParams().width);
        assertEquals(expectedSize, dynamicIcon.getLayoutParams().height);
    }

    @Test
    @DisableFeatures(OmniboxFeatureList.OMNIBOX_FUSEBOX_POPUP_VARIATIONS)
    public void popupIconSize_bottomSheetPreserves24dp() {
        PropertyModel model = createBottomSheetModel();
        FuseboxViewHolder viewHolder = createBottomSheetViewHolder();
        mBinder.bind(model, viewHolder, FuseboxProperties.COLOR_SCHEME);
        Resources res = mActivityController.get().getResources();
        int expectedBottomSheetIconSize =
                res.getDimensionPixelSize(R.dimen.fusebox_bottom_sheet_attachment_icon_size);

        ImageView tabIcon = viewHolder.popup.mTabButton.findViewById(R.id.start_icon);
        ViewGroup.LayoutParams layoutParams = tabIcon.getLayoutParams();
        assertEquals(expectedBottomSheetIconSize, layoutParams.width);
        assertEquals(expectedBottomSheetIconSize, layoutParams.height);

        ImageView fileIcon = viewHolder.popup.mFileButton.findViewById(R.id.start_icon);
        ViewGroup.LayoutParams fileLayoutParams = fileIcon.getLayoutParams();
        assertEquals(expectedBottomSheetIconSize, fileLayoutParams.width);
        assertEquals(expectedBottomSheetIconSize, fileLayoutParams.height);

        addModelButton(model, viewHolder);
        ImageView dynamicIcon = getDynamicButton(viewHolder.popup, 0).findViewById(R.id.start_icon);
        ViewGroup.LayoutParams dynamicLayoutParams = dynamicIcon.getLayoutParams();
        assertEquals(expectedBottomSheetIconSize, dynamicLayoutParams.width);
        assertEquals(expectedBottomSheetIconSize, dynamicLayoutParams.height);
    }

    @Test
    @EnableFeatures(OmniboxFeatureList.OMNIBOX_FUSEBOX_POPUP_VARIATIONS)
    public void popupIconSize_variationsEnabled_carouselTilesLargeListRowsUnchanged() {
        FuseboxViewHolder viewHolder =
                createViewHolder(
                        /* isBottomSheet= */ true,
                        /* useCarousel= */ true,
                        /* useScrollableCarousel= */ false,
                        CurrentTabPlacement.BELOW_ATTACHMENTS);
        mBinder.bind(createBottomSheetModel(), viewHolder, FuseboxProperties.COLOR_SCHEME);
        Resources res = mActivityController.get().getResources();
        int tileSize = res.getDimensionPixelSize(R.dimen.fusebox_carousel_item_large_icon_size);
        int rowSize = res.getDimensionPixelSize(R.dimen.fusebox_bottom_sheet_attachment_icon_size);
        assertFalse(viewHolder.popup.mCarouselTiles.isEmpty());
        assertFalse(viewHolder.popup.mListAttachmentButtons.isEmpty());

        for (View tile : viewHolder.popup.mCarouselTiles) {
            assertIconSize(tile, tileSize);
        }
        for (View row : viewHolder.popup.mListAttachmentButtons) {
            assertIconSize(row, rowSize);
        }
    }

    @Test
    @EnableFeatures(OmniboxFeatureList.OMNIBOX_FUSEBOX_POPUP_VARIATIONS)
    public void rowSpacing_currentTabBelowAttachments_appliesToRowsOnly() {
        PropertyModel model = createBottomSheetModel();
        FuseboxViewHolder viewHolder =
                createViewHolder(
                        /* isBottomSheet= */ true,
                        /* useCarousel= */ true,
                        /* useScrollableCarousel= */ false,
                        CurrentTabPlacement.BELOW_ATTACHMENTS);
        addModelButton(model, viewHolder);
        int margin =
                mActivityController
                        .get()
                        .getResources()
                        .getDimensionPixelSize(R.dimen.fusebox_bottom_sheet_item_vertical_margin);

        for (View row : viewHolder.popup.mListAttachmentButtons) {
            assertVerticalMargins(row, margin);
        }
        assertVerticalMargins(viewHolder.popup.mMoreOptionsButton, margin);
        assertVerticalMargins(getDynamicButton(viewHolder.popup, 0), margin);
        for (View tile : viewHolder.popup.mCarouselTiles) {
            assertVerticalMargins(tile, 0);
        }
    }

    @Test
    @EnableFeatures(OmniboxFeatureList.OMNIBOX_FUSEBOX_POPUP_VARIATIONS)
    public void rowSpacing_currentTabAboveAttachments_notApplied() {
        PropertyModel model = createBottomSheetModel();
        FuseboxViewHolder viewHolder =
                createViewHolder(
                        /* isBottomSheet= */ true,
                        /* useCarousel= */ false,
                        /* useScrollableCarousel= */ false,
                        CurrentTabPlacement.ABOVE_ATTACHMENTS);
        addModelButton(model, viewHolder);
        assertVerticalMargins(viewHolder.popup.mMoreOptionsButton, 0);
        assertVerticalMargins(getDynamicButton(viewHolder.popup, 0), 0);
    }

    @Test
    @EnableFeatures(OmniboxFeatureList.OMNIBOX_FUSEBOX_POPUP_VARIATIONS)
    public void rowSpacing_currentTabWithAttachments_notApplied() {
        FuseboxViewHolder viewHolder = createBottomSheetViewHolder();
        addModelButton(createBottomSheetModel(), viewHolder);
        assertVerticalMargins(viewHolder.popup.mMoreOptionsButton, 0);
        assertVerticalMargins(getDynamicButton(viewHolder.popup, 0), 0);
    }

    @Test
    @EnableFeatures(OmniboxFeatureList.OMNIBOX_FUSEBOX_POPUP_VARIATIONS)
    public void currentTabFavicon_variationsEnabled_inCarousel_iconSizedToCarousel() {
        PropertyModel model = createBottomSheetModel();
        FuseboxViewHolder viewHolder = createBottomSheetViewHolder();
        assertTrue(viewHolder.popup.mCarouselTiles.contains(viewHolder.popup.mAddCurrentTab));

        Bitmap favicon = UiUtils.createBitmap(/* size= */ 1, Color.RED);
        model.set(FuseboxProperties.POPUP_ATTACH_CURRENT_TAB_FAVICON, favicon);
        mBinder.bind(model, viewHolder, FuseboxProperties.COLOR_SCHEME);
        mBinder.bind(model, viewHolder, FuseboxProperties.POPUP_ATTACH_CURRENT_TAB_FAVICON);

        ImageView icon = viewHolder.popup.mAddCurrentTab.findViewById(R.id.start_icon);
        int expectedTileSize =
                mActivityController
                        .get()
                        .getResources()
                        .getDimensionPixelSize(R.dimen.fusebox_carousel_item_large_icon_size);
        assertEquals(expectedTileSize, icon.getLayoutParams().width);
        assertSame(favicon, ((BitmapDrawable) icon.getDrawable()).getBitmap());
    }

    @Test
    @EnableFeatures(OmniboxFeatureList.OMNIBOX_FUSEBOX_POPUP_VARIATIONS)
    public void popupText_bottomSheetCarousel_tilesUseTileText() {
        FuseboxViewHolder viewHolder = createBottomSheetViewHolder();
        mBinder.bind(createBottomSheetModel(), viewHolder, FuseboxProperties.COLOR_SCHEME);
        assertFalse(viewHolder.popup.mCarouselTiles.isEmpty());

        for (View tile : viewHolder.popup.mCarouselTiles) {
            TextView text = tile.findViewById(R.id.action_text);
            assertEquals(
                    mResourceProvider.getAttachmentButtonTextRes(),
                    Shadows.shadowOf(text).getTextAppearanceId());
        }
    }

    @Test
    @EnableFeatures(OmniboxFeatureList.OMNIBOX_FUSEBOX_POPUP_VARIATIONS)
    public void popupText_plusMenu_rowsUsePopupText() {
        assertFalse(mPopup.mListAttachmentButtons.isEmpty());

        for (View row : mPopup.mListAttachmentButtons) {
            TextView text = row.findViewById(R.id.action_text);
            assertEquals(
                    mResourceProvider.getPopupButtonTextRes(),
                    Shadows.shadowOf(text).getTextAppearanceId());
        }
    }

    @Test
    public void bind_popupMoreOptionsClicked() {
        FuseboxViewHolder viewHolder = createBottomSheetViewHolder();
        PropertyModel model = createBottomSheetModel();
        model.set(FuseboxProperties.POPUP_MORE_OPTIONS_CLICKED, mRunnable);
        mBinder.bind(model, viewHolder, FuseboxProperties.POPUP_MORE_OPTIONS_CLICKED);

        assertNotNull(viewHolder.popup.mMoreOptionsButton);
        viewHolder.popup.mMoreOptionsButton.performClick();
        verify(mRunnable).run();
    }

    @Test
    public void bind_popupMoreOptionsVisible() {
        FuseboxViewHolder viewHolder = createBottomSheetViewHolder();
        PropertyModel model = createBottomSheetModel();

        model.set(FuseboxProperties.POPUP_MORE_OPTIONS_VISIBLE, true);
        mBinder.bind(model, viewHolder, FuseboxProperties.POPUP_MORE_OPTIONS_VISIBLE);
        assertNotNull(viewHolder.popup.mMoreOptionsButton);
        assertEquals(View.VISIBLE, viewHolder.popup.mMoreOptionsButton.getVisibility());
        assertEquals(View.GONE, viewHolder.popup.mAccordionContainer.getVisibility());

        model.set(FuseboxProperties.POPUP_MORE_OPTIONS_VISIBLE, false);
        mBinder.bind(model, viewHolder, FuseboxProperties.POPUP_MORE_OPTIONS_VISIBLE);
        assertEquals(View.GONE, viewHolder.popup.mMoreOptionsButton.getVisibility());
        assertEquals(View.VISIBLE, viewHolder.popup.mAccordionContainer.getVisibility());
    }

    @Test
    public void popupMoreOptionsButton_themedWithColorScheme_incognitoAndDefault() {
        Activity activity = mActivityController.get();
        TextView moreOptionsText =
                mViewHolder.popup.mMoreOptionsButton.findViewById(R.id.action_text);
        ImageView moreOptionsEndIcon =
                mViewHolder.popup.mMoreOptionsButton.findViewById(R.id.end_icon);

        // Verify non-incognito default theme.
        setColorScheme(BrandedColorScheme.APP_DEFAULT);
        assertEquals(
                activity.getColorStateList(R.color.default_text_color_list),
                moreOptionsText.getTextColors());
        assertEquals(
                ChromeColors.getSecondaryIconTint(activity, /* forceLightIconTint= */ false),
                moreOptionsEndIcon.getImageTintList());

        // Verify incognito theme.
        setColorScheme(BrandedColorScheme.INCOGNITO);
        assertEquals(
                activity.getColorStateList(R.color.default_text_color_light_list),
                moreOptionsText.getTextColors());
        assertEquals(
                ChromeColors.getSecondaryIconTint(activity, /* forceLightIconTint= */ true),
                moreOptionsEndIcon.getImageTintList());
    }

    @Test
    public void bind_popupToolButtons_withAccordion() {
        OmniboxFeatures.setUseAccordionForTesting(true);

        PopupButtonData data1 =
                new PopupButtonData.Builder()
                        .setType(PopupButtonType.TOOL)
                        .setText("tool 1")
                        .build();
        PopupButtonData data2 =
                new PopupButtonData.Builder()
                        .setType(PopupButtonType.TOOL)
                        .setText("tool 2")
                        .build();

        mModel.set(FuseboxProperties.POPUP_TOOL_BUTTON_DATA_LIST, List.of(data1, data2));

        assertEquals(8, mPopup.mAccordionContainer.getChildCount());
        TextView text1 = getDynamicToolButton(0).findViewById(R.id.action_text);
        assertEquals("tool 1", text1.getText());
        TextView text2 = getDynamicToolButton(1).findViewById(R.id.action_text);
        assertEquals("tool 2", text2.getText());
    }

    @Test
    public void bind_popupAccordionExpanded() {
        FuseboxViewHolder viewHolder = createBottomSheetViewHolder();
        PropertyModel model = createBottomSheetModel();

        model.set(FuseboxProperties.POPUP_MORE_OPTIONS_VISIBLE, true);
        mBinder.bind(model, viewHolder, FuseboxProperties.POPUP_MORE_OPTIONS_VISIBLE);

        model.set(FuseboxProperties.POPUP_ACCORDION_EXPANDED, true);
        mBinder.bind(model, viewHolder, FuseboxProperties.POPUP_ACCORDION_EXPANDED);
        assertEquals(View.VISIBLE, viewHolder.popup.mAccordionContainer.getVisibility());

        model.set(FuseboxProperties.POPUP_ACCORDION_EXPANDED, false);
        mBinder.bind(model, viewHolder, FuseboxProperties.POPUP_ACCORDION_EXPANDED);
        assertEquals(View.GONE, viewHolder.popup.mAccordionContainer.getVisibility());
    }

    @Test
    public void bind_popupAttachmentsHeader_visibility() {
        mModel.set(FuseboxProperties.POPUP_ATTACHMENTS_HEADER_VISIBLE, true);
        assertEquals(View.VISIBLE, mPopup.mAttachmentsHeader.getVisibility());

        mModel.set(FuseboxProperties.POPUP_ATTACHMENTS_HEADER_VISIBLE, false);
        assertEquals(View.GONE, mPopup.mAttachmentsHeader.getVisibility());
    }

    @Test
    public void bind_popupAttachmentsHeader_headerPadding() {
        // Non-carousel (default): small vertical padding (8dp).
        mModel.set(FuseboxProperties.POPUP_ATTACHMENTS_HEADER_VISIBLE, true);
        int expectedSmallPadding =
                mActivityController
                        .get()
                        .getResources()
                        .getDimensionPixelSize(
                                R.dimen.fusebox_attachments_small_header_vertical_padding);
        assertEquals(expectedSmallPadding, mPopup.mAttachmentsHeader.getPaddingTop());
        assertEquals(expectedSmallPadding, mPopup.mAttachmentsHeader.getPaddingBottom());

        // Carousel: large vertical padding (14dp).
        PropertyModel carouselModel =
                new PropertyModel.Builder(FuseboxProperties.ALL_KEYS)
                        .with(FuseboxProperties.POPUP_USE_CAROUSEL, true)
                        .with(FuseboxProperties.POPUP_ATTACHMENTS_HEADER_VISIBLE, true)
                        .build();
        mBinder.bind(
                carouselModel, mViewHolder, FuseboxProperties.POPUP_ATTACHMENTS_HEADER_VISIBLE);
        int expectedLargePadding =
                mActivityController
                        .get()
                        .getResources()
                        .getDimensionPixelSize(
                                R.dimen.fusebox_attachments_large_header_vertical_padding);
        assertEquals(expectedLargePadding, mPopup.mAttachmentsHeader.getPaddingTop());
        assertEquals(expectedLargePadding, mPopup.mAttachmentsHeader.getPaddingBottom());
    }

    @Test
    public void bind_popupAttachmentsHeader_attachmentsContainerPadding() {
        int expectedCarouselPadding =
                mActivityController
                        .get()
                        .getResources()
                        .getDimensionPixelSize(R.dimen.fusebox_carousel_padding_top);

        // Vertical layout (default): top padding is always 0.
        mModel.set(FuseboxProperties.POPUP_ATTACHMENTS_HEADER_VISIBLE, true);
        assertEquals(0, mPopup.mAttachmentsContainer.getPaddingTop());
        mModel.set(FuseboxProperties.POPUP_ATTACHMENTS_HEADER_VISIBLE, false);
        assertEquals(0, mPopup.mAttachmentsContainer.getPaddingTop());

        // Carousel with header: top padding is 0.
        PropertyModel carouselModel =
                new PropertyModel.Builder(FuseboxProperties.ALL_KEYS)
                        .with(FuseboxProperties.POPUP_USE_CAROUSEL, true)
                        .with(FuseboxProperties.POPUP_ATTACHMENTS_HEADER_VISIBLE, true)
                        .build();
        mBinder.bind(
                carouselModel, mViewHolder, FuseboxProperties.POPUP_ATTACHMENTS_HEADER_VISIBLE);
        assertEquals(0, mPopup.mAttachmentsContainer.getPaddingTop());

        // Carousel without header: default carousel top padding (24dp) is restored.
        carouselModel.set(FuseboxProperties.POPUP_ATTACHMENTS_HEADER_VISIBLE, false);
        mBinder.bind(
                carouselModel, mViewHolder, FuseboxProperties.POPUP_ATTACHMENTS_HEADER_VISIBLE);
        assertEquals(expectedCarouselPadding, mPopup.mAttachmentsContainer.getPaddingTop());
    }

    @Test
    public void popupState_bottomSheet_hidesKeyboard() {
        mModel.set(FuseboxProperties.POPUP_STATE, PopupState.BOTTOM);
        verify(mKeyboardVisibilityDelegate).hideKeyboard(mViewHolder.parentView);
    }

    @Test
    public void popupState_hideBottomSheet_showsKeyboardIfFocused() {
        mViewHolder.plusButton.setVisibility(View.VISIBLE);
        mViewHolder.plusButton.setFocusableInTouchMode(true);
        assertTrue(mViewHolder.plusButton.requestFocus());
        assertEquals(mViewHolder.plusButton, mViewHolder.parentView.findFocus());

        mModel.set(FuseboxProperties.POPUP_STATE, PopupState.BOTTOM);
        mModel.set(FuseboxProperties.POPUP_STATE, PopupState.HIDDEN);

        verify(mKeyboardVisibilityDelegate).showKeyboard(mViewHolder.plusButton);
    }

    @Test
    public void popupState_floatingPopup_doesNotHideKeyboard() {
        mModel.set(FuseboxProperties.POPUP_STATE, PopupState.FLOATING);
        verify(mKeyboardVisibilityDelegate, never()).hideKeyboard(any());
    }

    @Test
    public void requestTypeLayout_narrowWidth_doesNotOverlapNavigateButton() {
        layoutFusebox(
                /* widthPx= */ 200,
                View.LAYOUT_DIRECTION_LTR,
                LONG_REQUEST_TYPE_LABEL,
                View.GONE,
                View.VISIBLE);

        assertEquals(TruncateAt.END, mViewHolder.requestType.getEllipsize());
        assertTrue(mViewHolder.requestType.getWidth() > 0);
        assertEquals(mViewHolder.plusButton.getRight(), mViewHolder.requestType.getLeft());
        assertEquals(
                mViewHolder.navigateButton.getLeft(),
                mViewHolder.requestType.getRight() + getRequestTypeEndMargin());
    }

    @Test
    public void requestTypeLayout_narrowWidth_doesNotOverlapMicButtonWhenNavigateGone() {
        layoutFusebox(
                /* widthPx= */ 200,
                View.LAYOUT_DIRECTION_LTR,
                LONG_REQUEST_TYPE_LABEL,
                View.VISIBLE,
                View.GONE);

        View micButton = mViewHolder.parentView.findViewById(R.id.mic_button);
        assertTrue(mViewHolder.requestType.getWidth() > 0);
        assertEquals(
                micButton.getLeft(),
                mViewHolder.requestType.getRight() + getRequestTypeEndMargin());
    }

    @Test
    public void requestTypeLayout_narrowWidth_doesNotOverlapLensButtonWhenMicGone() {
        layoutLocationBar(
                mViewHolder.parentView,
                /* widthPx= */ 200,
                View.LAYOUT_DIRECTION_LTR,
                LONG_REQUEST_TYPE_LABEL,
                View.GONE,
                View.VISIBLE,
                View.GONE);

        View lensButton = mViewHolder.parentView.findViewById(R.id.lens_camera_button);
        assertTrue(mViewHolder.requestType.getWidth() > 0);
        assertEquals(
                lensButton.getLeft(),
                mViewHolder.requestType.getRight() + getRequestTypeEndMargin());
    }

    @Test
    public void requestTypeLayout_narrowWidth_doesNotOverlapMicWhenBothMicAndNavigateVisible() {
        layoutFusebox(
                /* widthPx= */ 240,
                View.LAYOUT_DIRECTION_LTR,
                LONG_REQUEST_TYPE_LABEL,
                View.VISIBLE,
                View.VISIBLE);

        View micButton = mViewHolder.parentView.findViewById(R.id.mic_button);
        assertTrue(mViewHolder.requestType.getWidth() > 0);
        assertEquals(
                micButton.getLeft(),
                mViewHolder.requestType.getRight() + getRequestTypeEndMargin());
        assertEquals(mViewHolder.navigateButton.getLeft(), micButton.getRight());
    }

    @Test
    public void requestTypeLayout_allEndButtonsGone_expandsUpToParentEnd() {
        layoutFusebox(
                /* widthPx= */ 200,
                View.LAYOUT_DIRECTION_LTR,
                LONG_REQUEST_TYPE_LABEL,
                View.GONE,
                View.VISIBLE);
        int widthWithNavigate = mViewHolder.requestType.getWidth();

        layoutFusebox(
                /* widthPx= */ 200,
                View.LAYOUT_DIRECTION_LTR,
                LONG_REQUEST_TYPE_LABEL,
                View.GONE,
                View.GONE);
        assertTrue(mViewHolder.requestType.getWidth() > widthWithNavigate);
        assertEquals(
                mViewHolder.parentView.getWidth(),
                mViewHolder.requestType.getRight() + getRequestTypeEndMargin());
    }

    @Test
    public void requestTypeLayout_wideWidth_wrapsContentAlignedToPlusButton() {
        layoutFusebox(
                /* widthPx= */ 600, View.LAYOUT_DIRECTION_LTR, "AI Mode", View.GONE, View.VISIBLE);

        assertEquals(mViewHolder.plusButton.getRight(), mViewHolder.requestType.getLeft());
        assertTrue(
                mViewHolder.requestType.getRight() + getRequestTypeEndMargin()
                        < mViewHolder.navigateButton.getLeft());
    }

    @Test
    public void requestTypeLayout_rtl_alignsToPlusButtonAndDoesNotOverlapNavigateButton() {
        layoutFusebox(
                /* widthPx= */ 600, View.LAYOUT_DIRECTION_RTL, "AI Mode", View.GONE, View.VISIBLE);
        assertEquals(mViewHolder.plusButton.getLeft(), mViewHolder.requestType.getRight());

        layoutFusebox(
                /* widthPx= */ 200,
                View.LAYOUT_DIRECTION_RTL,
                LONG_REQUEST_TYPE_LABEL,
                View.GONE,
                View.VISIBLE);
        assertTrue(mViewHolder.requestType.getWidth() > 0);
        assertEquals(mViewHolder.plusButton.getLeft(), mViewHolder.requestType.getRight());
        assertEquals(
                mViewHolder.navigateButton.getRight(),
                mViewHolder.requestType.getLeft() - getRequestTypeEndMargin());
    }

    @Test
    @Config(qualifiers = "sw600dp")
    public void requestTypeLayout_tabletDesktopDensityPopover_collapsesGoneMargins() {
        ConstraintLayout parent = createDesktopTabletPopoverLocationBar();
        View micButton = parent.findViewById(R.id.mic_button);
        View navigateButton = parent.findViewById(R.id.navigate_button);
        View requestType = parent.findViewById(R.id.fusebox_request_type);
        int endMargin = ((MarginLayoutParams) requestType.getLayoutParams()).getMarginEnd();
        assertTrue(((MarginLayoutParams) micButton.getLayoutParams()).getMarginStart() > 0);

        // Gone desktop mic/lens margins (6dp) must collapse to 0px against navigate_button.
        layoutLocationBar(
                parent,
                /* widthPx= */ 240,
                View.LAYOUT_DIRECTION_LTR,
                LONG_REQUEST_TYPE_LABEL,
                View.GONE,
                View.GONE,
                View.VISIBLE);
        assertEquals(navigateButton.getLeft(), requestType.getRight() + endMargin);

        // All end buttons gone: zero phantom margin leak from gone buttons.
        layoutLocationBar(
                parent,
                /* widthPx= */ 240,
                View.LAYOUT_DIRECTION_LTR,
                LONG_REQUEST_TYPE_LABEL,
                View.GONE,
                View.GONE,
                View.GONE);
        assertEquals(parent.getWidth(), requestType.getRight() + endMargin);
    }

    @Test
    @Config(qualifiers = "sw600dp")
    public void requestTypeLayout_tabletDesktopDensityPopover_respectsMicButton() {
        ConstraintLayout parent = createDesktopTabletPopoverLocationBar();
        View micButton = parent.findViewById(R.id.mic_button);
        View requestType = parent.findViewById(R.id.fusebox_request_type);
        int endMargin = ((MarginLayoutParams) requestType.getLayoutParams()).getMarginEnd();

        // Popover AIM tool mode with mic visible (both with and without navigate_button).
        layoutLocationBar(
                parent,
                /* widthPx= */ 240,
                View.LAYOUT_DIRECTION_LTR,
                LONG_REQUEST_TYPE_LABEL,
                View.VISIBLE,
                View.GONE,
                View.VISIBLE);
        assertEquals(micButton.getLeft(), requestType.getRight() + endMargin);

        layoutLocationBar(
                parent,
                /* widthPx= */ 240,
                View.LAYOUT_DIRECTION_LTR,
                LONG_REQUEST_TYPE_LABEL,
                View.VISIBLE,
                View.GONE,
                View.GONE);
        assertEquals(micButton.getLeft(), requestType.getRight() + endMargin);
    }
}
