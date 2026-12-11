// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.android_webview.test

import android.view.KeyEvent
import androidx.compose.foundation.focusable
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.focus.onFocusChanged
import androidx.compose.ui.platform.ComposeView
import androidx.compose.ui.test.junit4.v2.createEmptyComposeRule
import androidx.compose.ui.viewinterop.AndroidView
import androidx.test.filters.MediumTest
import java.util.concurrent.Callable
import java.util.concurrent.atomic.AtomicBoolean
import org.chromium.android_webview.test.util.CommonResources
import org.chromium.base.ThreadUtils
import org.chromium.base.test.util.Batch
import org.chromium.base.test.util.CriteriaHelper
import org.chromium.base.test.util.Feature
import org.chromium.base.test.util.HistogramWatcher
import org.chromium.content_public.browser.test.util.TestCallbackHelperContainer.OnPageFinishedHelper
import org.junit.Rule
import org.junit.Test
import org.junit.runner.RunWith

/** Reusable Composable wrapper for embedding AwTestContainerView. */
@Composable
fun WebViewHost(
  containerView: AwTestContainerView,
  modifier: Modifier = Modifier.fillMaxSize(),
  visible: Boolean = true,
) {
  if (visible) {
    AndroidView(
      modifier = modifier,
      factory = { containerView },
    )
  }
}

@RunWith(AwJUnit4ClassRunner::class)
@Batch(Batch.PER_CLASS)
class AwComposeTest {

  @get:Rule val mActivityTestRule = AwActivityTestRule()

  @get:Rule val mComposeTestRule = createEmptyComposeRule()

  private fun setComposeContent(content: @Composable () -> Unit) {
    ThreadUtils.runOnUiThreadBlocking {
      val composeView = ComposeView(mActivityTestRule.activity).apply { setContent(content) }
      mActivityTestRule.activity.addView(composeView)
    }
  }

  private fun loadPage(containerView: AwTestContainerView, helper: OnPageFinishedHelper) {
    mActivityTestRule.loadDataAsync(
      containerView.awContents,
      CommonResources.ABOUT_HTML,
      "text/html",
      false,
    )
    helper.waitForNext()
  }

  @Test
  @MediumTest
  @Feature("AndroidWebView")
  fun testWebViewInCompose() {
    val histogramWatcher =
      HistogramWatcher.newSingleRecordWatcher("Android.WebView.ComposeHierarchyDepth", 1)
    val client = TestAwContentsClient()
    val containerView =
      ThreadUtils.runOnUiThreadBlocking<AwTestContainerView> {
        mActivityTestRule.createDetachedAwTestContainerView(client)
      }

    setComposeContent { WebViewHost(containerView = containerView) }

    loadPage(containerView, client.onPageFinishedHelper)
    histogramWatcher.assertExpected()
  }

  @Test
  @MediumTest
  @Feature("AndroidWebView")
  fun testWebViewNotInCompose() {
    val histogramWatcher =
      HistogramWatcher.newSingleRecordWatcher("Android.WebView.ComposeHierarchyDepth", 0)
    val client = TestAwContentsClient()
    val containerView = mActivityTestRule.createAwTestContainerViewOnMainSync(client)

    loadPage(containerView, client.onPageFinishedHelper)
    histogramWatcher.assertExpected()
  }

  @Test
  @MediumTest
  @Feature("AndroidWebView")
  fun testToggleWebViewVisibility() {
    val client = TestAwContentsClient()
    val containerView =
      ThreadUtils.runOnUiThreadBlocking<AwTestContainerView> {
        mActivityTestRule.createDetachedAwTestContainerView(client)
      }
    var showWebView by mutableStateOf(true)

    setComposeContent {
      WebViewHost(containerView = containerView, visible = showWebView)
    }

    loadPage(containerView, client.onPageFinishedHelper)

    // Hide WebView (detaches from window)
    ThreadUtils.runOnUiThreadBlocking { showWebView = false }
    mComposeTestRule.waitForIdle()

    // Show WebView (reattaches to window)
    ThreadUtils.runOnUiThreadBlocking { showWebView = true }
    mComposeTestRule.waitForIdle()

    loadPage(containerView, client.onPageFinishedHelper)
  }

  /**
   * Hosts a WebView between two focusable composables and focuses a link inside it. Returns the
   * WebView and a flag tracking whether the composable above it is focused.
   */
  private fun setUpFocusedWebViewBetweenComposables(): Pair<AwTestContainerView, AtomicBoolean> {
    val client = TestAwContentsClient()
    val containerView =
      ThreadUtils.runOnUiThreadBlocking<AwTestContainerView> {
        mActivityTestRule.createDetachedAwTestContainerView(client)
      }
    val topFocused = AtomicBoolean()
    setComposeContent {
      Column {
        Box(
          Modifier.fillMaxWidth()
            .weight(1f)
            .onFocusChanged { topFocused.set(it.isFocused) }
            .focusable(),
        )
        WebViewHost(containerView, Modifier.weight(1f))
        Box(Modifier.fillMaxWidth().weight(1f).focusable())
      }
    }
    val awContents = containerView.awContents
    AwActivityTestRule.enableJavaScriptOnUiThread(awContents)
    mActivityTestRule.loadHtmlSync(
      awContents,
      client.onPageFinishedHelper,
      "<a id='a' href='#'>Link</a>",
    )
    // Make sure the WebView is attached and laid out, otherwise requestFocus() can silently fail.
    mComposeTestRule.waitForIdle()
    ThreadUtils.runOnUiThreadBlocking { containerView.requestFocus() }
    CriteriaHelper.pollInstrumentationThread(
      Callable {
        mActivityTestRule.executeJavaScriptAndWaitForResult(
          awContents,
          client,
          "document.getElementById('a').focus(); document.hasFocus()",
        ) == "true"
      },
    )
    return Pair(containerView, topFocused)
  }

  @Test
  @MediumTest
  @Feature("AndroidWebView")
  fun testShiftTabMovesFocusFromWebViewToComposableAbove() {
    val (containerView, topFocused) = setUpFocusedWebViewBetweenComposables()

    val shiftTab =
      KeyEvent(
        /* downTime= */ 0,
        /* eventTime= */ 0,
        KeyEvent.ACTION_DOWN,
        KeyEvent.KEYCODE_TAB,
        /* repeat= */ 0,
        KeyEvent.META_SHIFT_ON,
      )
    ThreadUtils.runOnUiThreadBlocking { containerView.dispatchKeyEvent(shiftTab) }

    CriteriaHelper.pollUiThread(Callable { topFocused.get() })
  }

  @Test
  @MediumTest
  @Feature("AndroidWebView")
  fun testDpadUpMovesFocusFromWebViewToComposableAbove() {
    val (containerView, topFocused) = setUpFocusedWebViewBetweenComposables()

    // Unlike Shift+Tab, DPAD_UP leaves WebView through handleKeyboardEvent() and Compose's 2D
    // focus search.
    val dpadUp = KeyEvent(KeyEvent.ACTION_DOWN, KeyEvent.KEYCODE_DPAD_UP)
    ThreadUtils.runOnUiThreadBlocking { containerView.dispatchKeyEvent(dpadUp) }

    CriteriaHelper.pollUiThread(Callable { topFocused.get() })
  }
}
