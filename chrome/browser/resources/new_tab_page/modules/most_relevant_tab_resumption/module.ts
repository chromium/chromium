// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://resources/cr_elements/cr_icon/cr_icon.js';
import 'chrome://resources/cr_elements/cr_icon_button/cr_icon_button.js';
import 'chrome://resources/cr_elements/icons.html.js';
import './page_favicon.js';
import '../icons.html.js';
import '../info_dialog.js';
import '../module_header.js';
import '../widget_platform/widget_sign_in_prompt.js';

import {assert} from 'chrome://resources/js/assert.js';
import type {PropertyValues} from 'chrome://resources/lit/v3_0/lit.rollup.js';
import {CrLitElement} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import {I18nMixinLit, loadTimeData} from '../../i18n_setup.js';
import {recordEnumeration, recordLogValue, recordOccurrence, recordSmallCount} from '../../metrics_utils.js';
import {ScoredURLUserAction} from '../../most_relevant_tab_resumption.mojom-webui.js';
import type {URLVisit} from '../../url_visit_types.mojom-webui.js';
import {VisitSource} from '../../url_visit_types.mojom-webui.js';
import {ModuleDescriptor} from '../module_descriptor.js';
import type {MenuItem, ModuleHeaderElement} from '../module_header.js';

import {getCss} from './module.css.js';
import {getHtml} from './module.html.js';
import {MostRelevantTabResumptionProxyImpl} from './most_relevant_tab_resumption_proxy.js';

export const MAX_URL_VISITS = 5;

// Minimum height of the visits list, in pixels, at which the widget platform
// shows the band label above the secondary visits (a 2-row tall widget; a
// default 1-row 360px widget has ~270px of list height).
const BAND_LABEL_MIN_LIST_HEIGHT = 400;

export interface MostRelevantTabResumptionModuleElement {
  $: {
    moduleHeader: ModuleHeaderElement,
    urlVisits: HTMLElement,
  };
}

export class MostRelevantTabResumptionModuleElement extends I18nMixinLit
(CrLitElement) {
  static get is() {
    return 'ntp-most-relevant-tab-resumption-module';
  }

  static override get styles() {
    return getCss();
  }

  override render() {
    return getHtml.bind(this)();
  }

  static override get properties() {
    return {
      /** The type of module width (wide, narrow, ...). */
      format: {
        type: String,
        reflect: true,
      },

      /** The cluster displayed by this element. */
      urlVisits: {type: Array},

      /**
       * To determine whether to show the module with the device icon.
       */
      shouldShowDeviceIcon_: {
        type: Boolean,
        reflect: true,
      },

      showInfoDialog_: {type: Boolean},
    };
  }

  accessor format: string = 'wide';
  accessor urlVisits: URLVisit[] = [];
  /**
   * To determine whether the favicon service should use the host if
   * the url does not produce a match.
   */
  protected readonly fallbackToHost_: boolean =
      loadTimeData.getBoolean('mostRelevantTabResumptionModuleFallbackToHost');
  protected accessor shouldShowDeviceIcon_: boolean = false;
  protected accessor showInfoDialog_: boolean = false;
  protected readonly allowFaviconServerFallback_: boolean =
      loadTimeData.getBoolean(
          'mostRelevantTabResumptionAllowFaviconServerFallback');
  protected readonly widgetPlatformEnabled_: boolean =
      loadTimeData.getBoolean('widgetPlatformEnabled');
  private readonly isSignedIn_: boolean = loadTimeData.getBoolean('isSignedIn');
  private resizeObserver_: ResizeObserver|null = null;
  private measureRafId_: number|null = null;

  override connectedCallback() {
    super.connectedCallback();
    this.toggleAttribute(
        'widget-platform-enabled', this.widgetPlatformEnabled_);
    // Re-observe after the element is moved in the DOM (e.g. widget drag and
    // drop), since disconnecting tears the observer down.
    this.observeContainer_();
  }

  override disconnectedCallback() {
    super.disconnectedCallback();
    if (this.measureRafId_ !== null) {
      cancelAnimationFrame(this.measureRafId_);
      this.measureRafId_ = null;
    }
    if (this.resizeObserver_) {
      this.resizeObserver_.disconnect();
      this.resizeObserver_ = null;
    }
  }

  override firstUpdated(changedProperties: PropertyValues<this>) {
    super.firstUpdated(changedProperties);
    this.observeContainer_();
  }

  override updated(changedProperties: PropertyValues<this>) {
    super.updated(changedProperties);
    if (this.widgetPlatformEnabled_ && !this.shouldShowSignInPrompt_() &&
        changedProperties.has('urlVisits')) {
      this.updateVisibleItems_();
    }
  }

  private observeContainer_() {
    if (!this.isConnected || !this.widgetPlatformEnabled_ ||
        this.shouldShowSignInPrompt_() || this.resizeObserver_) {
      return;
    }
    const container =
        this.shadowRoot.querySelector<HTMLElement>('#urlVisitsList');
    if (!container) {
      return;
    }
    this.resizeObserver_ = new ResizeObserver(() => {
      this.scheduleUpdateVisibleItems_();
    });
    this.resizeObserver_.observe(container);
  }

  private scheduleUpdateVisibleItems_() {
    if (this.measureRafId_ !== null) {
      return;
    }
    this.measureRafId_ = requestAnimationFrame(() => {
      this.measureRafId_ = null;
      this.updateVisibleItems_();
    });
  }

  /**
   * Fits the widget platform layout to the visits list height: falls back to a
   * compact hero when the hero card does not fit, shows the band label on tall
   * widgets, and hides whole secondary rows that would be clipped. Visibility
   * is toggled directly on the DOM so the layout settles in a single pass.
   */
  private updateVisibleItems_() {
    const container =
        this.shadowRoot.querySelector<HTMLElement>('#urlVisitsList');
    if (!container) {
      return;
    }
    this.removeAttribute('compact-hero');
    const hero = container.querySelector<HTMLElement>('#heroVisit');
    const section = container.querySelector<HTMLElement>('#secondarySection');
    const bandLabel = container.querySelector<HTMLElement>('#bandLabel');
    const rows =
        Array.from(container.querySelectorAll<HTMLElement>('.widget-row'));

    // Reset to the default state before measuring so growing the widget
    // reveals previously hidden items.
    if (section) {
      section.hidden = false;
    }
    if (bandLabel) {
      bandLabel.hidden = true;
    }
    for (const row of rows) {
      row.hidden = false;
    }

    const containerRect = container.getBoundingClientRect();
    if (!hero || containerRect.height <= 0) {
      this.setHiddenRowCount_(0);
      return;
    }

    if (hero.getBoundingClientRect().height > containerRect.height + 0.5) {
      this.setAttribute('compact-hero', '');
    }

    let hiddenRows = 0;
    if (section && bandLabel && rows.length > 0) {
      if (containerRect.height >= BAND_LABEL_MIN_LIST_HEIGHT) {
        bandLabel.hidden = false;
        hiddenRows = this.hideOverflowingRows_(container, rows);
        // Never orphan the band label: drop it if no secondary row fits.
        if (hiddenRows === rows.length) {
          bandLabel.hidden = true;
        }
      }
      if (bandLabel.hidden) {
        hiddenRows = this.hideOverflowingRows_(container, rows);
      }
      section.hidden = hiddenRows === rows.length;
    }
    this.setHiddenRowCount_(hiddenRows);
  }

  /**
   * Hides every secondary row extending past the bottom of `container` and
   * returns the number of hidden rows.
   */
  private hideOverflowingRows_(
      container: HTMLElement, rows: HTMLElement[]): number {
    for (const row of rows) {
      row.hidden = false;
    }
    const maxBottom = container.getBoundingClientRect().bottom + 0.5;
    let hiddenRows = 0;
    for (const row of rows) {
      if (hiddenRows > 0 || row.getBoundingClientRect().bottom > maxBottom) {
        row.hidden = true;
        hiddenRows++;
      }
    }
    return hiddenRows;
  }

  private setHiddenRowCount_(count: number) {
    const footerCount =
        this.shadowRoot.querySelector<HTMLElement>('#footerCount');
    if (!footerCount) {
      return;
    }
    footerCount.hidden = count === 0;
    footerCount.textContent = count > 0 ?
        this.i18n('modulesTabResumptionWidgetMoreCount', count) :
        '';
  }

  protected shouldShowSignInPrompt_(): boolean {
    return this.widgetPlatformEnabled_ && !this.isSignedIn_;
  }

  protected getMenuItems_(): MenuItem[] {
    return [
      {
        action: 'disable',
        icon: loadTimeData.getBoolean('webuiRoundedIconsEnabled') ?
            'modules:block' :
            'modules:block-old',
        text: this.i18nRecursive(
            '', 'modulesDisableButtonTextV2', 'modulesTabResumptionTitle'),
      },
      {
        action: 'info',
        icon: loadTimeData.getBoolean('webuiRoundedIconsEnabled') ?
            'modules:info' :
            'modules:info-old',
        text: this.i18n('moduleInfoButtonTitle'),
      },
    ];
  }

  protected onDisableButtonClick_() {
    this.fire('disable-module', {
      message: loadTimeData.getStringF(
          'modulesDisableToastMessage',
          loadTimeData.getString('modulesThisTypeOfCardText')),
    });
  }

  protected onSeeMoreButtonClick_() {
    this.fire('usage');
    recordOccurrence('NewTabPage.TabResumption.SeeMoreClick');
  }

  protected onDismissButtonClick_(e: Event) {
    e.preventDefault();   // Stop navigation
    e.stopPropagation();  // Stop firing of click handler
    const urlVisitElem =
        (e.currentTarget as HTMLElement).closest<HTMLElement>('[data-index]')!;
    const index = Number(urlVisitElem.dataset['index']);
    const urlVisit = this.urlVisits[index];
    assert(urlVisit);

    recordSmallCount('NewTabPage.TabResumption.VisitDismissIndex', index);
    MostRelevantTabResumptionProxyImpl.getInstance().handler.dismissURLVisit(
        urlVisit);

    this.urlVisits =
        [...this.urlVisits.slice(0, index), ...this.urlVisits.slice(index + 1)];
    assert(this.urlVisits.length >= 0);

    // In the widget platform, dismissing the last visit keeps the widget on
    // the grid so that it can render its zero state.
    const eventName = this.urlVisits.length > 0 || this.widgetPlatformEnabled_ ?
        'dismiss-module-element' :
        'dismiss-module-instance';
    this.fire(eventName, {
      message: loadTimeData.getString('modulesTabResumptionSingleDismiss'),
      restoreCallback: () => {
        recordSmallCount('NewTabPage.TabResumption.VisitRestoreIndex', index);
        this.urlVisits = [
          ...this.urlVisits.slice(0, index),
          urlVisit,
          ...this.urlVisits.slice(index),
        ];
        MostRelevantTabResumptionProxyImpl.getInstance()
            .handler.restoreURLVisit(urlVisit);
      },
    });
  }

  protected onUrlVisitClick_(e: Event) {
    this.fire('usage');
    const currentTarget = e.currentTarget as HTMLElement;
    const index = Number(currentTarget.dataset['index']);
    const urlVisit = this.urlVisits[index];
    assert(urlVisit);

    recordSmallCount('NewTabPage.TabResumption.ClickIndex', index);
    recordEnumeration(
        'NewTabPage.TabResumption.Visit.ClickSource', urlVisit.source,
        VisitSource.MAX_VALUE + 1);

    // Calculate the number of milliseconds in the difference. Max is 4 days.
    recordLogValue(
        'NewTabPage.TabResumption.TimeElapsedSinceLastVisit',
        /*min=*/ 60 * 1000,
        /*max=*/ 4 * 24 * 60 * 60 * 1000,
        /*buckets=*/ 50,
        /*value=*/ Number(urlVisit.relativeTime.microseconds / 1000n));

    MostRelevantTabResumptionProxyImpl.getInstance().handler.recordAction(
        ScoredURLUserAction.kActivated, urlVisit.urlKey,
        urlVisit.trainingRequestId);
  }

  protected computeDomain_(urlVisit: URLVisit): string {
    try {
      const domain = (new URL(urlVisit.url)).hostname;
      return domain.replace(/^www\./, '');
    } catch {
      return '';
    }
  }

  protected computeDeviceName_(urlVisit: URLVisit): string|null {
    return urlVisit.sessionName;
  }

  protected computeShouldShowDeviceName_(urlVisit: URLVisit): boolean {
    return !!this.computeDeviceName_(urlVisit);
  }

  protected computeHeroSubtitle_(urlVisit: URLVisit): string {
    const parts = [
      this.computeDeviceName_(urlVisit),
      urlVisit.decoration.displayString,
    ].filter(part => !!part);
    return parts.length > 0 ? parts.join(' \u00b7 ') :
                              this.computeDomain_(urlVisit);
  }

  protected computeWidgetRowMeta_(urlVisit: URLVisit): string {
    return this.computeDeviceName_(urlVisit) ||
        urlVisit.decoration.displayString;
  }

  protected getVisibleUrlVisits_(): URLVisit[] {
    return this.urlVisits.slice(0, MAX_URL_VISITS);
  }

  protected onInfoButtonClick_() {
    this.showInfoDialog_ = true;
  }

  protected onInfoDialogClose_() {
    this.showInfoDialog_ = false;
  }

  protected getCheckSmallIcon_(): string {
    return loadTimeData.getBoolean('webuiRoundedIconsEnabled') ?
        'modules:check-small' :
        'modules:done-old';
  }
}

export type ModuleElement = MostRelevantTabResumptionModuleElement;

declare global {
  interface HTMLElementTagNameMap {
    'ntp-most-relevant-tab-resumption-module':
        MostRelevantTabResumptionModuleElement;
  }
}

customElements.define(
    MostRelevantTabResumptionModuleElement.is,
    MostRelevantTabResumptionModuleElement);

async function createElement():
    Promise<MostRelevantTabResumptionModuleElement|null> {
  const widgetPlatformEnabled =
      loadTimeData.getBoolean('widgetPlatformEnabled');
  if (widgetPlatformEnabled && !loadTimeData.getBoolean('isSignedIn')) {
    return document.createElement('ntp-most-relevant-tab-resumption-module');
  }
  const {urlVisits} = await MostRelevantTabResumptionProxyImpl.getInstance()
                          .handler.getURLVisits();
  if (!urlVisits || (!widgetPlatformEnabled && urlVisits.length === 0)) {
    return null;
  }

  const element =
      document.createElement('ntp-most-relevant-tab-resumption-module');
  element.urlVisits = urlVisits;

  // TODO(crbug.com/591904849): Record kSeen only for visits visible within the
  // clipped widget viewport.
  const seenUrlVisits =
      widgetPlatformEnabled ? urlVisits : urlVisits.slice(0, MAX_URL_VISITS);
  seenUrlVisits.forEach((urlVisit) => {
    MostRelevantTabResumptionProxyImpl.getInstance().handler.recordAction(
        ScoredURLUserAction.kSeen, urlVisit.urlKey, urlVisit.trainingRequestId);
  });

  return element;
}

export const mostRelevantTabResumptionDescriptor: ModuleDescriptor =
    new ModuleDescriptor(
        /*id=*/ 'tab_resumption', createElement);
