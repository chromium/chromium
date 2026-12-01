// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import '/strings.m.js';
import 'chrome://resources/js/action_link.js';
// <if expr="is_ios">
import 'chrome://resources/js/ios/web_ui.js';
// </if>

import './status_box.js';
import './policy_table.js';
// <if expr="not is_ios and not is_android">
import './promotion_banner_section_container.js';
// </if>
import 'chrome://resources/cr_elements/cr_button/cr_button.js';
import 'chrome://resources/cr_elements/cr_checkbox/cr_checkbox.js';
import 'chrome://resources/cr_elements/cr_toolbar/cr_toolbar.js';
import 'chrome://resources/cr_elements/cr_icon/cr_icon.js';
import 'chrome://resources/cr_elements/icons.html.js';
import 'chrome://resources/cr_elements/cr_action_menu/cr_action_menu.js';

import {AnchorAlignment} from 'chrome://resources/cr_elements/cr_action_menu/cr_action_menu.js';
import type {CrActionMenuElement} from 'chrome://resources/cr_elements/cr_action_menu/cr_action_menu.js';
import type {CrCheckboxElement} from 'chrome://resources/cr_elements/cr_checkbox/cr_checkbox.js';
import type {CrToolbarElement} from 'chrome://resources/cr_elements/cr_toolbar/cr_toolbar.js';
import {sendWithPromise} from 'chrome://resources/js/cr.js';
import {FocusOutlineManager} from 'chrome://resources/js/focus_outline_manager.js';
import {loadTimeData} from 'chrome://resources/js/load_time_data.js';
import {CrLitElement} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import {BrowserProxy} from './browser_proxy.js';
import {GetPoliciesReason} from './policy.mojom-webui.js';
import type {PolicyGroupNames, PolicyGroupsResponse, Status} from './policy.mojom-webui.js';
import {getCss} from './policy_app.css.js';
import {getHtml} from './policy_app.html.js';
import {OPTIONAL_POLICY_COLUMNS, OptionalPolicyColumn} from './policy_columns.js';
import type {PolicyTableModel} from './policy_table.js';

export class PolicyAppElement extends CrLitElement {
  static get is() {
    return 'policy-app';
  }

  static override get styles() {
    return getCss();
  }

  override render() {
    return getHtml.bind(this)();
  }

  static override get properties() {
    return {
      filterPattern_: {type: String},
      showUnset_: {type: Boolean},
      visibleColumns_: {type: Array},
      status_: {type: Object},
      policyGroups_: {type: Array},
      // <if expr="not is_ios and not is_android">
      shouldShowPromo_: {type: Boolean},
      // </if>
      // <if expr="not is_ios and not is_android and not is_chromeos">
      shouldShowCommandLineArgumentsWarning_: {type: Boolean},
      commandLineArguments_: {type: String},
      // </if>
      toastText_: {type: String},
      reloadButtonDisabled_: {type: Boolean},
      hideExportButton_: {type: Boolean},
      // <if expr="not is_chromeos">
      uploadReportButtonDisabled_: {type: Boolean},
      enableReportButton_: {type: Boolean},
      hideUploadReportButton_: {type: Boolean},
      // </if>
    };
  }

  protected accessor filterPattern_: string = '';
  protected accessor showUnset_: boolean = false;
  protected accessor visibleColumns_: OptionalPolicyColumn[] = [
    ...OPTIONAL_POLICY_COLUMNS,
  ];
  protected accessor status_: Record<string, Status> = {};
  protected accessor policyGroups_: PolicyTableModel[] = [];
  // <if expr="not is_ios and not is_android">
  protected accessor shouldShowPromo_: boolean = false;
  // </if>
  // <if expr="not is_ios and not is_android and not is_chromeos">
  protected accessor shouldShowCommandLineArgumentsWarning_: boolean = false;
  protected accessor commandLineArguments_: string = '';
  // </if>
  protected accessor toastText_: string = '';
  protected accessor reloadButtonDisabled_: boolean = false;
  protected accessor hideExportButton_: boolean = false;
  // <if expr="not is_chromeos">
  protected accessor uploadReportButtonDisabled_: boolean = false;
  protected accessor enableReportButton_: boolean = false;
  protected accessor hideUploadReportButton_: boolean = false;
  // </if>

  protected readonly columnOptions_:
      Array<{id: OptionalPolicyColumn, label: string}> = [
        {
          id: OptionalPolicyColumn.VALUE,
          label: loadTimeData.getString('headerValue'),
        },
        {
          id: OptionalPolicyColumn.SOURCE,
          label: loadTimeData.getString('headerSource'),
        },
        {
          id: OptionalPolicyColumn.SCOPE,
          label: loadTimeData.getString('headerScope'),
        },
        {
          id: OptionalPolicyColumn.LEVEL,
          label: loadTimeData.getString('headerLevel'),
        },
        {
          id: OptionalPolicyColumn.STATUS,
          label: loadTimeData.getString('headerStatus'),
        },
      ];

  private toastTimeoutId_: number|null = null;
  private policyPageMojoMigrationEnabled_ =
      loadTimeData.getBoolean('policyPageMojoMigrationEnabled');
  private hasUserModifiedColumns_: boolean = false;
  private smallScreenMediaQuery_: MediaQueryList|null = null;
  private boundOnSmallScreenChanged_:
      ((e: MediaQueryListEvent) => void)|null = null;
  private boundOnPopState_: (() => void)|null = null;

  override async connectedCallback() {
    this.smallScreenMediaQuery_ = window.matchMedia('(max-width: 768px)');
    if (!this.hasUserModifiedColumns_) {
      this.visibleColumns_ = this.getDefaultVisibleColumns_();
    }

    // Normalize unrecognized subpaths (such as `/logs` when policy logging is
    // disabled) to `/` while preserving query parameters (like `?filter=`) and
    // the URL fragment.
    if (!loadTimeData.getString('acceptedPaths')
             .split('|')
             .includes(window.location.pathname)) {
      const url = new URL(window.location.href);
      url.pathname = '/';
      this.replaceHistoryUrl_(url.href);
    }

    super.connectedCallback();

    this.boundOnSmallScreenChanged_ = () => {
      if (!this.hasUserModifiedColumns_) {
        this.visibleColumns_ = this.getDefaultVisibleColumns_();
      }
    };
    this.smallScreenMediaQuery_.addEventListener(
        'change', this.boundOnSmallScreenChanged_);

    this.syncFilterFromUrl_();
    this.boundOnPopState_ = () => this.syncFilterFromUrl_();
    window.addEventListener('popstate', this.boundOnPopState_);

    // Listeners must be setup before any `await` calls. Otherwise, the initial
    // data will be dropped.
    BrowserProxy.listenForStatusUpdated(
        (status: Record<string, Status>) => this.status_ = status);
    BrowserProxy.listenForPoliciesUpdated(
        (names: Record<string, PolicyGroupNames>,
         groups: PolicyGroupsResponse) =>
            this.onPoliciesReceived_(names, groups));

    if (this.policyPageMojoMigrationEnabled_) {
      const message = await BrowserProxy.getDebugString();
      console.info(message);
    }

    FocusOutlineManager.forDocument(document);

    // <if expr="not is_ios and not is_android">
    this.shouldShowPromo_ = await BrowserProxy.checkPromotionEligibility();
    // </if>

    // <if expr="not is_ios and not is_android and not is_chromeos">
    this.shouldShowCommandLineArgumentsWarning_ =
        loadTimeData.getBoolean('hasCustomCommandLineArguments');
    this.commandLineArguments_ =
        loadTimeData.getString('customCommandLineArguments');
    // </if>

    this.hideExportButton_ = loadTimeData.valueExists('hideExportButton') &&
        loadTimeData.getBoolean('hideExportButton');
    // <if expr="not is_chromeos">
    this.hideUploadReportButton_ =
        loadTimeData.valueExists('hideUploadReportButton') &&
        loadTimeData.getBoolean('hideUploadReportButton');
    // </if>

    if (!this.policyPageMojoMigrationEnabled_) {
      sendWithPromise<void>('listenPoliciesUpdates');
    }
  }

  override disconnectedCallback() {
    super.disconnectedCallback();
    if (this.smallScreenMediaQuery_ && this.boundOnSmallScreenChanged_) {
      this.smallScreenMediaQuery_.removeEventListener(
          'change', this.boundOnSmallScreenChanged_);
    }
    this.smallScreenMediaQuery_ = null;
    this.boundOnSmallScreenChanged_ = null;

    if (this.boundOnPopState_) {
      window.removeEventListener('popstate', this.boundOnPopState_);
      this.boundOnPopState_ = null;
    }
  }

  // <if expr="not is_ios and not is_android">
  protected onPromoDismiss_() {
    BrowserProxy.setBannerDismissed();
    this.shouldShowPromo_ = false;
  }

  protected onPromoRedirect_() {
    BrowserProxy.recordBannerRedirected();
    window.open(
        'https://admin.google.com/ac/chrome/guides/' +
            '?ref=browser&utm_source=chrome_policy_cec',
        '_blank',
    );
  }
  // </if>

  private onPoliciesReceived_(
      policyNames: Record<string, PolicyGroupNames>,
      policyGroupsResponse: PolicyGroupsResponse) {
    const policyGroups = policyGroupsResponse.policyGroups;
    const policyIds: string[] = policyGroupsResponse.policyIdsPresentationOrder;

    this.policyGroups_ = policyIds.map((id: string) => {
      const knownPolicyNames =
          policyNames[id] ? policyNames[id].policyNames : [];
      const group = policyGroups[id]!;
      const knownPolicyNamesSet = new Set(knownPolicyNames);
      const receivedPolicyNames =
          group.policies ? Object.keys(group.policies) : [];
      const allPolicyNames =
          Array.from(new Set([...knownPolicyNames, ...receivedPolicyNames]));
      const policies = allPolicyNames.map(
          name => Object.assign(
              {
                name,
                link: [
                  policyNames['chrome']?.policyNames,
                  policyNames['precedence']?.policyNames,
                ].includes(knownPolicyNames) &&
                        knownPolicyNamesSet.has(name) ?
                    `https://chromeenterprise.google/policies/?policy=${name}` :
                    undefined,
                isExtension: group.isExtension || false,
              },
              group?.policies[name]));

      return {
        name: group.forSigninScreen ?
            `${group.name} [${loadTimeData.getString('signinProfile')}]` :
            group.name,
        // For Web Apps (PWAs), multiple subpath PWAs sharing the same origin
        // are keyed by scope URL in `policyGroups` so their map keys (`id`)
        // don't collide, while `group.id` holds the display origin.
        id: (group.isWebApp && group.id) ? group.id : id,
        isExtension: group.isExtension,
        isWebApp: group.isWebApp,
        policies,
        ...(group.precedenceOrder && {precedenceOrder: group.precedenceOrder}),
      };
    });

    // <if expr="not is_chromeos">
    const isNonEmpty = (value: unknown) =>
        Array.isArray(value) ? value.length > 0 : !!value;
    this.enableReportButton_ = [
      'CloudReportingEnabled',
      'CloudProfileReportingEnabled',
      'UserSecuritySignalsReporting',
      'SaasUsageReportingDomainUrlsForBrowsers',
      'SaasUsageReportingDomainUrlsForProfiles',
    ].some(p => isNonEmpty(policyGroups['chrome']?.policies[p]?.value));
    // </if>
    this.reloadPoliciesDone_();
  }



  protected onSearchChanged_(e: CustomEvent<string>) {
    const query = e.detail;
    this.filterPattern_ = query.toLowerCase();
    this.updateUrlFilter_(query);
  }

  protected onColumnsClick_(e: Event) {
    this.shadowRoot.querySelector<CrActionMenuElement>('#columnsMenu')!.showAt(
        e.currentTarget as HTMLElement, {
          anchorAlignmentX: AnchorAlignment.AFTER_START,
          anchorAlignmentY: AnchorAlignment.AFTER_END,
          noOffset: true,
        });
  }

  protected isColumnVisible_(column: OptionalPolicyColumn): boolean {
    return this.visibleColumns_.includes(column);
  }

  protected onColumnCheckboxChange_(e: CustomEvent<boolean>) {
    const checkbox = e.currentTarget as CrCheckboxElement;
    const column =
        checkbox.dataset['column'] as OptionalPolicyColumn | undefined;
    if (!column) {
      return;
    }
    this.hasUserModifiedColumns_ = true;
    // Assign a new array reference (rather than mutating in place) so Lit
    // propagates `visibleColumns` changes to child `<policy-table>` elements.
    if (e.detail && !this.visibleColumns_.includes(column)) {
      this.visibleColumns_ = [...this.visibleColumns_, column];
    } else if (!e.detail) {
      this.visibleColumns_ = this.visibleColumns_.filter(col => col !== column);
    }
  }

  private getDefaultVisibleColumns_(): OptionalPolicyColumn[] {
    if (this.smallScreenMediaQuery_?.matches) {
      return [OptionalPolicyColumn.VALUE];
    }
    return [...OPTIONAL_POLICY_COLUMNS];
  }

  private syncFilterFromUrl_() {
    const params = new URLSearchParams(window.location.search);
    const urlFilter = params.get('filter') ?? '';
    const toolbar =
        this.shadowRoot.querySelector<CrToolbarElement>('cr-toolbar');
    if (toolbar) {
      const searchField = toolbar.getSearchField();
      if (searchField.getValue() !== urlFilter) {
        searchField.setValue(urlFilter, /*noEvent=*/ true);
      }
      this.filterPattern_ = searchField.getValue().toLowerCase();
    } else {
      this.filterPattern_ = urlFilter.toLowerCase();
    }
  }

  private updateUrlFilter_(query: string) {
    const url = new URL(window.location.href);
    if (query) {
      url.searchParams.set('filter', query);
    } else {
      url.searchParams.delete('filter');
    }
    if (url.href !== window.location.href) {
      this.replaceHistoryUrl_(url.href);
    }
  }

  // <if expr="not is_ios">
  private replaceHistoryUrl_(url: string) {
    try {
      window.history.replaceState({}, '', url);
    } catch {
    }
  }
  // </if>
  // <if expr="is_ios">
  // On iOS `WKWebView`, `chrome:` uses a custom `WKURLSchemeHandler` where
  // `History.replaceState` throws `SecurityError` on pathname/query rewrites
  // after `ios/web` dispatches `willChangeState`, leaving navigation state
  // stuck if invoked.
  private replaceHistoryUrl_(_url: string) {}
  // </if>

  protected onReloadPoliciesClick_() {
    this.reloadButtonDisabled_ = true;
    this.showToast_(loadTimeData.getString('reloadingPolicies'));
    BrowserProxy.reloadPolicies();
  }

  protected onMoreActionsClick_(e: Event) {
    this.shadowRoot.querySelector<CrActionMenuElement>('#actionMenu')!.showAt(
        e.currentTarget as HTMLElement, {
          anchorAlignmentX: AnchorAlignment.AFTER_START,
          anchorAlignmentY: AnchorAlignment.AFTER_END,
          noOffset: true,
        });
  }

  protected async onExportPoliciesClick_() {
    this.closeActionMenu_();
    const policies = await BrowserProxy.getPolicies(GetPoliciesReason.kExport);
    this.downloadJson_(policies);
  }

  protected async onCopyPoliciesClick_() {
    this.closeActionMenu_();
    const policies = await BrowserProxy.getPolicies(GetPoliciesReason.kCopy);
    navigator.clipboard.writeText(policies);
    this.showToast_(loadTimeData.getString('copyPoliciesDone'));
  }

  // <if expr="not is_chromeos">
  protected onUploadReportClick_() {
    this.closeActionMenu_();
    this.uploadReportButtonDisabled_ = true;
    this.showToast_(loadTimeData.getString('reportUploading'));
    BrowserProxy.uploadReport().then(() => {
      this.uploadReportButtonDisabled_ = false;
      this.showToast_(loadTimeData.getString('reportUploaded'));
    });
  }

  protected onViewLogsClick_() {
    this.closeActionMenu_();
    window.location.href = 'chrome://policy/logs';
  }
  // </if>

  protected onShowUnsetCheckedChanged_(e: CustomEvent<{value: boolean}>) {
    this.showUnset_ = e.detail.value;
  }

  protected hasStatus_(): boolean {
    return Object.values(this.status_)
        .some(boxStatus => !!boxStatus.policyDescriptionKey);
  }

  private closeActionMenu_() {
    this.shadowRoot.querySelector<CrActionMenuElement>('#actionMenu')!.close();
  }

  private showToast_(content: string) {
    this.toastText_ = content;
    if (this.toastTimeoutId_) {
      clearTimeout(this.toastTimeoutId_);
    }
    this.toastTimeoutId_ = setTimeout(() => {
      this.toastText_ = '';
      this.toastTimeoutId_ = null;
    }, 2000);
  }

  private downloadJson_(json: string) {
    const jsonObject = JSON.parse(json);
    const timestamp = new Date(Date.now()).toLocaleString(undefined, {
      dateStyle: 'short',
      timeStyle: 'long',
    });

    jsonObject.policyExportTime = timestamp;
    const blob = new Blob(
        [JSON.stringify(jsonObject, null, 3)], {type: 'application/json'});
    const blobUrl = URL.createObjectURL(blob);
    const link = document.createElement('a');
    link.href = blobUrl;
    link.download =
        `policies_${timestamp.replace(/ GMT[+-]\d+:\d+/g, '')}.json`;

    document.body.appendChild(link);
    link.dispatchEvent(new MouseEvent(
        'click', {bubbles: true, cancelable: true, view: window}));
    document.body.removeChild(link);
    this.showToast_(loadTimeData.getString('exportPoliciesDone'));
  }

  private reloadPoliciesDone_() {
    if (this.reloadButtonDisabled_) {
      this.reloadButtonDisabled_ = false;
      this.showToast_(loadTimeData.getString('reloadPoliciesDone'));
    }
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'policy-app': PolicyAppElement;
  }
}

customElements.define(PolicyAppElement.is, PolicyAppElement);
