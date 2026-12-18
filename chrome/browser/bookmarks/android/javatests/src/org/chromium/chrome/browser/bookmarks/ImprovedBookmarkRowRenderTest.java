// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.bookmarks;

import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyLong;
import static org.mockito.Mockito.doAnswer;

import static org.chromium.components.browser_ui.widget.ListItemBuilder.buildSimpleMenuItem;

import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.drawable.BitmapDrawable;
import android.view.ViewGroup;
import android.widget.FrameLayout;
import android.widget.LinearLayout;

import androidx.test.InstrumentationRegistry;
import androidx.test.filters.MediumTest;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.invocation.InvocationOnMock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;

import org.chromium.base.ThreadUtils;
import org.chromium.base.supplier.LazyOneshotSupplier;
import org.chromium.base.test.BaseActivityTestRule;
import org.chromium.base.test.params.ParameterAnnotations;
import org.chromium.base.test.params.ParameterAnnotations.ClassParameter;
import org.chromium.base.test.params.ParameterSet;
import org.chromium.base.test.params.ParameterizedRunner;
import org.chromium.base.test.util.Batch;
import org.chromium.base.test.util.Feature;
import org.chromium.base.test.util.RequiresRestart;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.bookmarks.BookmarkUiPrefs.BookmarkRowDisplayPref;
import org.chromium.chrome.browser.bookmarks.ImprovedBookmarkRowProperties.ImageVisibility;
import org.chromium.chrome.test.ChromeJUnit4RunnerDelegate;
import org.chromium.chrome.test.util.ChromeRenderTestRule;
import org.chromium.components.browser_ui.widget.BrowserUiListMenuUtils;
import org.chromium.components.commerce.core.ShoppingService;
import org.chromium.components.payments.ui.CurrencyFormatter;
import org.chromium.components.payments.ui.CurrencyFormatterJni;
import org.chromium.components.power_bookmarks.ProductPrice;
import org.chromium.components.power_bookmarks.ShoppingSpecifics;
import org.chromium.ui.listmenu.ListMenu;
import org.chromium.ui.modelutil.MVCListAdapter.ModelList;
import org.chromium.ui.modelutil.PropertyModel;
import org.chromium.ui.modelutil.PropertyModelChangeProcessor;
import org.chromium.ui.test.util.BlankUiTestActivity;
import org.chromium.ui.test.util.NightModeTestUtils;

import java.io.IOException;
import java.util.Arrays;
import java.util.List;

/** Render tests for {@link ImprovedBookmarkRow} when it does not represent a folder. */
@RunWith(ParameterizedRunner.class)
@ParameterAnnotations.UseRunnerDelegate(ChromeJUnit4RunnerDelegate.class)
@Batch(Batch.PER_CLASS)
public class ImprovedBookmarkRowRenderTest {
    private static final long MICRO_CURRENCY_QUOTIENT = 1000000;

    @ClassParameter
    private static final List<ParameterSet> sClassParams =
            Arrays.asList(
                    new ParameterSet().value(true, true).name("VisualRow_NightModeEnabled"),
                    new ParameterSet().value(true, false).name("VisualRow_NightModeDisabled"),
                    new ParameterSet().value(false, true).name("CompactRow_NightModeEnabled"),
                    new ParameterSet().value(false, false).name("CompactRow_NightModeDisabled"));

    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Rule
    public BaseActivityTestRule<BlankUiTestActivity> mActivityTestRule =
            new BaseActivityTestRule<>(BlankUiTestActivity.class);

    @Rule
    public ChromeRenderTestRule mRenderTestRule =
            ChromeRenderTestRule.Builder.withPublicCorpus()
                    .setRevision(7)
                    .setBugComponent(ChromeRenderTestRule.Component.UI_BROWSER_BOOKMARKS)
                    .build();

    @Mock private CurrencyFormatter.Natives mCurrencyFormatterJniMock;
    @Mock private ShoppingService mShoppingService;

    private final boolean mUseVisualRowLayout;

    private Bitmap mBitmap;
    private ImprovedBookmarkRow mImprovedBookmarkRow;
    private LinearLayout mContentView;
    private PropertyModel mModel;

    public ImprovedBookmarkRowRenderTest(boolean useVisualRowLayout, boolean nightModeEnabled) {
        mUseVisualRowLayout = useVisualRowLayout;
        mRenderTestRule.setVariantPrefix(mUseVisualRowLayout ? "visual_" : "compact_");

        // Sets a fake background color to make the screenshots easier to compare with bare eyes.
        NightModeTestUtils.setUpNightModeForBlankUiTestActivity(nightModeEnabled);
        mRenderTestRule.setNightModeEnabled(nightModeEnabled);
    }

    @Before
    public void setUp() throws Exception {
        mActivityTestRule.launchActivity(null);
        mActivityTestRule.getActivity().setTheme(R.style.Theme_BrowserUI_DayNight);

        CurrencyFormatterJni.setInstanceForTesting(mCurrencyFormatterJniMock);
        doAnswer((InvocationOnMock invocation) -> "$" + invocation.getArgument(1))
                .when(mCurrencyFormatterJniMock)
                .format(anyLong(), any());

        int bitmapSize =
                mActivityTestRule
                        .getActivity()
                        .getResources()
                        .getDimensionPixelSize(R.dimen.improved_bookmark_start_image_size_visual);
        mBitmap = Bitmap.createBitmap(bitmapSize, bitmapSize, Bitmap.Config.ARGB_8888);
        mBitmap.eraseColor(Color.GREEN);

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mContentView = new LinearLayout(mActivityTestRule.getActivity());
                    mContentView.setBackgroundColor(Color.WHITE);

                    FrameLayout.LayoutParams params =
                            new FrameLayout.LayoutParams(
                                    ViewGroup.LayoutParams.MATCH_PARENT,
                                    ViewGroup.LayoutParams.WRAP_CONTENT);
                    mActivityTestRule.getActivity().setContentView(mContentView, params);

                    mImprovedBookmarkRow =
                            ImprovedBookmarkRow.buildView(
                                    mActivityTestRule.getActivity(), mUseVisualRowLayout);
                    mContentView.removeAllViews();
                    mContentView.addView(mImprovedBookmarkRow);

                    @BookmarkRowDisplayPref
                    int displayPref =
                            mUseVisualRowLayout
                                    ? BookmarkRowDisplayPref.VISUAL
                                    : BookmarkRowDisplayPref.COMPACT;
                    mModel =
                            new PropertyModel.Builder(ImprovedBookmarkRowProperties.ALL_KEYS)
                                    .with(ImprovedBookmarkRowProperties.TITLE, "test title")
                                    .with(
                                            ImprovedBookmarkRowProperties.DESCRIPTION,
                                            "test description")
                                    .with(
                                            ImprovedBookmarkRowProperties.START_ICON_DRAWABLE,
                                            LazyOneshotSupplier.fromSupplier(
                                                    () ->
                                                            new BitmapDrawable(
                                                                    mActivityTestRule
                                                                            .getActivity()
                                                                            .getResources(),
                                                                    mBitmap)))
                                    .with(ImprovedBookmarkRowProperties.SELECTED, false)
                                    .with(
                                            ImprovedBookmarkRowProperties.LIST_MENU_BUTTON_DELEGATE,
                                            () -> buildListMenu())
                                    .with(
                                            ImprovedBookmarkRowProperties.START_IMAGE_VISIBILITY,
                                            ImageVisibility.DRAWABLE)
                                    .with(
                                            ImprovedBookmarkRowProperties.START_IMAGE_SIZE,
                                            BookmarkViewUtils.getImageIconSize(
                                                    mActivityTestRule.getActivity().getResources(),
                                                    displayPref))
                                    .with(
                                            ImprovedBookmarkRowProperties.START_IMAGE_CORNER_RADIUS,
                                            BookmarkViewUtils.getImageIconCornerRadius(
                                                    mActivityTestRule.getActivity().getResources(),
                                                    displayPref))
                                    .with(ImprovedBookmarkRowProperties.START_ICON_TINT, null)
                                    .with(
                                            ImprovedBookmarkRowProperties.END_IMAGE_VISIBILITY,
                                            ImageVisibility.MENU)
                                    .build();

                    PropertyModelChangeProcessor.create(
                            mModel, mImprovedBookmarkRow, ImprovedBookmarkRowViewBinder::bind);
                });

        InstrumentationRegistry.getInstrumentation().waitForIdleSync();
    }

    @After
    public void tearDown() {
        NightModeTestUtils.tearDownNightModeForBlankUiTestActivity();
    }

    ListMenu buildListMenu() {
        ModelList listItems = new ModelList();
        listItems.add(buildSimpleMenuItem(R.string.bookmark_item_select));
        listItems.add(buildSimpleMenuItem(R.string.bookmark_item_delete));
        listItems.add(buildSimpleMenuItem(R.string.bookmark_item_edit));
        listItems.add(buildSimpleMenuItem(R.string.bookmark_item_move));

        ListMenu.Delegate delegate = (item, view) -> {};
        return BrowserUiListMenuUtils.getBasicListMenu(
                mActivityTestRule.getActivity(), listItems, delegate);
    }

    @Test
    @MediumTest
    @Feature({"RenderTest"})
    @RequiresRestart("crbug.com/344662663")
    public void testNormal() throws IOException {
        mRenderTestRule.render(mContentView, "normal");
    }

    @Test
    @MediumTest
    @Feature({"RenderTest"})
    public void testLongUrlDescription() throws IOException {
        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        mModel.set(
                                ImprovedBookmarkRowProperties.DESCRIPTION,
                                "www.paypal.com.attacker.controlled.subdomain.evil.tld"));
        mRenderTestRule.render(mContentView, "long_url_description");
    }

    @Test
    @MediumTest
    @Feature({"RenderTest"})
    public void testDisabled() throws IOException {
        ThreadUtils.runOnUiThreadBlocking(
                () -> mModel.set(ImprovedBookmarkRowProperties.ENABLED, false));
        mRenderTestRule.render(mContentView, "disabled");
    }

    @Test
    @MediumTest
    @Feature({"RenderTest"})
    public void testEndImageVisibility() throws IOException {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mModel.set(
                            ImprovedBookmarkRowProperties.END_IMAGE_VISIBILITY,
                            ImageVisibility.DRAWABLE);
                    mModel.set(
                            ImprovedBookmarkRowProperties.END_IMAGE_RES,
                            R.drawable.outline_chevron_right_24dp);
                });
        mRenderTestRule.render(mContentView, "end_image_visibility");
    }

    @Test
    @MediumTest
    @Feature({"RenderTest"})
    public void testLocalBookmarkItem() throws IOException {
        ThreadUtils.runOnUiThreadBlocking(
                () -> mModel.set(ImprovedBookmarkRowProperties.IS_LOCAL_BOOKMARK, true));
        mRenderTestRule.render(mContentView, "local_bookmark");
    }

    @Test
    @MediumTest
    @Feature({"RenderTest"})
    public void testLocalBookmarkItemWithChevron() throws IOException {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mModel.set(ImprovedBookmarkRowProperties.IS_LOCAL_BOOKMARK, true);
                    mModel.set(
                            ImprovedBookmarkRowProperties.END_IMAGE_VISIBILITY,
                            ImageVisibility.DRAWABLE);
                    mModel.set(
                            ImprovedBookmarkRowProperties.END_IMAGE_RES,
                            R.drawable.outline_chevron_right_24dp);
                });
        mRenderTestRule.render(mContentView, "local_bookmark_wtih_chevron");
    }

    @Test
    @MediumTest
    @Feature({"RenderTest"})
    public void testSelected() throws IOException {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mModel.set(ImprovedBookmarkRowProperties.SELECTION_ACTIVE, true);
                    mModel.set(ImprovedBookmarkRowProperties.SELECTED, true);
                });
        mRenderTestRule.render(mContentView, "selected");
    }

    @Test
    @MediumTest
    @Feature({"RenderTest"})
    public void testNormal_withPriceTrackingEnabled() throws IOException {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    ShoppingSpecifics specifics =
                            ShoppingSpecifics.newBuilder()
                                    .setCurrentPrice(
                                            ProductPrice.newBuilder()
                                                    .setCurrencyCode("USD")
                                                    .setAmountMicros(50 * MICRO_CURRENCY_QUOTIENT)
                                                    .build())
                                    .setPreviousPrice(
                                            ProductPrice.newBuilder()
                                                    .setCurrencyCode("USD")
                                                    .setAmountMicros(100 * MICRO_CURRENCY_QUOTIENT)
                                                    .build())
                                    .build();
                    ShoppingAccessoryCoordinator coordinator =
                            new ShoppingAccessoryCoordinator(
                                    mActivityTestRule.getActivity(), specifics, mShoppingService);
                    coordinator.setPriceTrackingEnabled(true);

                    if (mUseVisualRowLayout) {
                        mModel.set(
                                ImprovedBookmarkRowProperties.ACCESSORY_VIEW,
                                coordinator.getView());
                    }
                });
        mRenderTestRule.render(mContentView, "normal_with_price_tracking_enabled");
    }

    @Test
    @MediumTest
    @Feature({"RenderTest"})
    public void testNormal_withPriceTrackingDisabled() throws IOException {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    ShoppingSpecifics specifics =
                            ShoppingSpecifics.newBuilder()
                                    .setCurrentPrice(
                                            ProductPrice.newBuilder()
                                                    .setCurrencyCode("USD")
                                                    .setAmountMicros(50 * MICRO_CURRENCY_QUOTIENT)
                                                    .build())
                                    .setPreviousPrice(
                                            ProductPrice.newBuilder()
                                                    .setCurrencyCode("USD")
                                                    .setAmountMicros(100 * MICRO_CURRENCY_QUOTIENT)
                                                    .build())
                                    .build();
                    ShoppingAccessoryCoordinator coordinator =
                            new ShoppingAccessoryCoordinator(
                                    mActivityTestRule.getActivity(), specifics, mShoppingService);
                    coordinator.setPriceTrackingEnabled(false);

                    mModel.set(ImprovedBookmarkRowProperties.ACCESSORY_VIEW, coordinator.getView());
                });
        mRenderTestRule.render(mContentView, "normal_with_price_tracking_disabled");
    }

    @Test
    @MediumTest
    @Feature({"RenderTest"})
    public void testSoftwareCanvasRendering() throws IOException {
        Bitmap bitmap =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> {
                            Bitmap b =
                                    Bitmap.createBitmap(
                                            mContentView.getWidth(),
                                            mContentView.getHeight(),
                                            Bitmap.Config.ARGB_8888);
                            Canvas c = new Canvas(b);
                            mContentView.draw(c);
                            return b;
                        });
        mRenderTestRule.compareForResult(bitmap, "software_canvas");
    }
}
