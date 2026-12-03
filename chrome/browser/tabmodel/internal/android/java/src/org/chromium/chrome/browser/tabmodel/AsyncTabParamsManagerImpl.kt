// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.
package org.chromium.chrome.browser.tabmodel

import android.util.SparseArray
import org.chromium.chrome.browser.profiles.OtrProfileId
import org.chromium.chrome.browser.profiles.Profile
import org.chromium.chrome.browser.tab.Tab

/**
 * Data that will be used later when a tab is opened via an intent. Often only the necessary subset
 * of the data will be set. All data is removed once the tab finishes initializing.
 */
class AsyncTabParamsManagerImpl internal constructor() : AsyncTabParamsManager {
  /** A map of tab IDs to AsyncTabParams consumed by Activities started asynchronously. */
  private val mAsyncTabParams = SparseArray<AsyncTabParams>()
  private var mAddedToIncognitoTabHostRegistry = false

  override fun add(tabId: Int, params: AsyncTabParams) {
    val previous = mAsyncTabParams[tabId]
    if (previous !== params) previous?.detachFromOriginalModel()
    mAsyncTabParams.put(tabId, params)
    if (!mAddedToIncognitoTabHostRegistry) {
      // Make sure async incognito tabs are taken into account when, for example,
      // checking if any incognito tabs exist.
      IncognitoTabHostRegistry.getInstance().register(AsyncTabsIncognitoTabHost(this))
      mAddedToIncognitoTabHostRegistry = true
    }
  }

  override fun getAsyncTabParams() = mAsyncTabParams

  override fun hasParamsForTabId(tabId: Int) = mAsyncTabParams[tabId] != null

  override fun hasParamsWithTabToReparent(): Boolean {
    forEachTab {
      return true
    }
    return false
  }

  override fun hasParamsWithTabToReparent(tabId: Int): Boolean {
    val params = mAsyncTabParams[tabId]
    return params != null && params.tabToReparent != null
  }

  override fun remove(tabId: Int): AsyncTabParams? {
    val data = mAsyncTabParams[tabId]
    mAsyncTabParams.remove(tabId)
    return data
  }

  @SuppressWarnings("UseKtx")
  override fun destroyParamsForRecreation(recreationToken: Long): Int {
    if (recreationToken == AsyncTabParams.NO_RECREATION_TOKEN) return 0
    val orphaned = ArrayList<AsyncTabParams>()
    // Iterate in reverse because removeAt() shifts later indices.
    for (i in mAsyncTabParams.size() - 1 downTo 0) {
      val params = mAsyncTabParams.valueAt(i)
      if (params.recreationToken != recreationToken) continue
      mAsyncTabParams.removeAt(i)
      orphaned.add(params)
    }
    // Destroy after the loop so that a destroy that reaches back into this map cannot shift
    // indices.
    for (params in orphaned) params.destroy()
    return orphaned.size
  }

  @SuppressWarnings("UseKtx")
  private inline fun forEachTab(action: (tab: Tab) -> Unit) {
    val params = mAsyncTabParams
    for (i in 0 until params.size()) {
      val tab = params.valueAt(i).tabToReparent
      if (tab != null) {
        action(tab)
      }
    }
  }

  private class AsyncTabsIncognitoTabHost(
    private val mAsyncTabParamsManager: AsyncTabParamsManagerImpl,
  ) : IncognitoTabHost {

    @SuppressWarnings("UseKtx")
    override fun hasIncognitoTabs(otrProfile: Profile?): Boolean {
      val params = mAsyncTabParamsManager.mAsyncTabParams
      for (i in 0 until params.size()) {
        val param = params.valueAt(i)
        if (param.isIncognito && param.matchesProfile(otrProfile)) {
          return true
        }
      }
      return false
    }

    @SuppressWarnings("UseKtx")
    override fun closeAllIncognitoTabs(originalProfile: Profile?, otrProfileId: OtrProfileId?) {
      assert(originalProfile != null || otrProfileId == null)
      val params = mAsyncTabParamsManager.mAsyncTabParams
      // Iterate in reverse to avoid SparseArray index shifting / gc() compaction hazards when
      // removing elements.
      for (i in params.size() - 1 downTo 0) {
        val param = params.valueAt(i)
        if (param.isIncognito && param.matchesCloseTarget(originalProfile, otrProfileId)) {
          params.removeAt(i)
          param.destroy()
        }
      }
    }

    override fun closeAllIncognitoTabsOnInit(
      originalProfile: Profile?,
      otrProfileId: OtrProfileId?,
    ) {
      closeAllIncognitoTabs(originalProfile, otrProfileId)
    }

    override fun isActiveModel(otrProfile: Profile) = false
  }
}

private fun AsyncTabParams.matchesCloseTarget(
  originalProfile: Profile?,
  otrProfileId: OtrProfileId?,
): Boolean {
  if (originalProfile == null) return true
  val entryProfile: Profile? =
    tabToReparent?.profile ?: webContents?.let { Profile.fromWebContents(it) }
  if (entryProfile == null) return false
  if (otrProfileId != null && entryProfile.otrProfileId != otrProfileId) return false
  return entryProfile == originalProfile || entryProfile.originalProfile == originalProfile
}

private fun AsyncTabParams.matchesProfile(targetOtrProfile: Profile?): Boolean {
  if (targetOtrProfile == null) return true
  val entryProfile: Profile? =
    tabToReparent?.profile ?: webContents?.let { Profile.fromWebContents(it) }
  return entryProfile == targetOtrProfile
}

private val AsyncTabParams.isIncognito: Boolean
  get() {
    val tab = tabToReparent
    val isIncognitoTab = (tab?.isIncognitoBranded ?: false) || (tab?.isOffTheRecord ?: false)
    val isIncognitoWebContents = webContents?.isIncognito ?: false
    return isIncognitoTab || isIncognitoWebContents
  }
