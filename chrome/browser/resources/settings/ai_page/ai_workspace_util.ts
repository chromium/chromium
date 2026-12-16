// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {PrefService} from '/shared/settings/prefs2/pref_service.js';
import {OpenWindowProxyImpl} from 'chrome://resources/js/open_window_proxy.js';

import {loadTimeData} from '../i18n_setup.js';
import {AiPageInteractions, MetricsBrowserProxyImpl} from '../metrics_browser_proxy.js';

export function openGoogleSearchAiModeWorkspaceUrl() {
  const metricsBrowserProxy = MetricsBrowserProxyImpl.getInstance();
  metricsBrowserProxy.recordAiPageInteractions(
      AiPageInteractions.GOOGLE_SEARCH_AI_MODE_WORKSPACE_CLICK);
  metricsBrowserProxy.recordAction(
      'Settings.AiPage.GoogleSearchAiModeWorkspaceEntryPointClick');

  let isRestricted = false;
  try {
    const consentState =
        PrefService.getInstance()
            .getPref<number>('contextual_search.drive_consent_state')
            .value;
    isRestricted = consentState === 1;  // DriveConsentState::kRestricted
  } catch (e) {
    console.error(
        'Failed to read contextual_search.drive_consent_state pref:', e);
  }

  let url;
  try {
    url = loadTimeData.getString(
        isRestricted ? 'googleSearchAiModeRestrictedUrl' :
                       'googleSearchAiModeWorkspaceUrl');
  } catch (e) {
    console.error('Failed to read URL from loadTimeData:', e);
    return;
  }

  OpenWindowProxyImpl.getInstance().openUrl(url);
}
