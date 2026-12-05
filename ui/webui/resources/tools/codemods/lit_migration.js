// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import path from 'node:path';

const replacements = new Map([
  // Classes/Mixins
  ['HelpBubbleMixin', 'HelpBubbleMixinLit'],
  ['I18nMixin', 'I18nMixinLit'],
  ['PolymerElement', 'CrLitElement'],
  ['PrefServiceObserverMixin', 'PrefServiceObserverMixinLit'],
  ['WebUiListenerMixin', 'WebUiListenerMixinLit'],

  // URLs
  [
    '../help_bubble_mixin.js',
    '//resources/cr_components/help_bubble/help_bubble_mixin_lit.js',
  ],
  [
    './help_bubble_mixin.js',
    '//resources/cr_components/help_bubble/help_bubble_mixin_lit.js',
  ],
  [
    '../i18n_mixin.js',
    '//resources/cr_elements/i18n_mixin_lit.js',
  ],
  [
    './i18n_mixin.js',
    '//resources/cr_elements/i18n_mixin_lit.js',
  ],
  [
    '../pref_service_observer_mixin.js',
    '/shared/settings/prefs2/pref_service_observer_mixin_lit.js',
  ],
  [
    '../../web_ui_listener_mixin.js',
    'chrome://resources/cr_elements/web_ui_listener_mixin_lit.js',
  ],
  [
    '../web_ui_listener_mixin.js',
    'chrome://resources/cr_elements/web_ui_listener_mixin_lit.js',
  ],
  [
    '//resources/polymer/v3_0/polymer/polymer_bundled.min.js',
    '//resources/lit/v3_0/lit.rollup.js',
  ],

  // Print Preview Mixins
  ['SettingsMixin', 'SettingsMixinLit'],
  ['SelectMixin', 'SelectMixinLit'],
  ['settings_mixin.js', 'settings_mixin_lit.js'],
  ['select_mixin.js', 'select_mixin_lit.js'],
]);

const OLD_GET_TEMPLATE = `static get template() {
    return getTemplate();
  }`;

const NEW_GET_TEMPLATE = `static override get styles() {
    return getCss();
  }

  override render() {
    return getHtml.bind(this)();
  }`;

function getOldTemplateImport(basename) {
  return `import {getTemplate} from './${basename}.html.js';`;
}

function getNewTemplateImport(basename) {
  return `import {getCss} from './${basename}.css.js';
import {getHtml} from './${basename}.html.js';`;
}

export default function transformer(file, api) {
  // First perform easy regex based transformations that don't require a  parser
  // and a full AST representation.

  let source = file.source;

  // Step 1: Replace Classes, Mixins and URLs.
  for (const [from, to] of replacements.entries()) {
    source = source.replaceAll(from, to);
  }

  // Step 2: Replace getTemplate import.
  const basename = path.basename(file.path, '.ts');
  const OLD_TEMPLATE_IMPORT = getOldTemplateImport(basename);
  const NEW_TEMPLATE_IMPORT = getNewTemplateImport(basename);
  source = source.replace(OLD_TEMPLATE_IMPORT, NEW_TEMPLATE_IMPORT);

  // Step 3: Replace 'getTemplate()' calls.
  source = source.replace(OLD_GET_TEMPLATE, NEW_GET_TEMPLATE);

  // Step 4: Replace 'static get properties() {...}'
  source = source.replace(
      'static get properties() {', 'static override get properties() {');

  // Step5: Update 'reflectToAttribute' attribute
  source = source.replaceAll('reflectToAttribute: true', 'reflect: true');

  // Step6: Replace 'declare' keywords with 'accessor'
  source = source.replaceAll(' declare ', ' accessor ');
  source = source.replaceAll(' accessor private ', ' private accessor ');

  // Step7: Update ready() callbacks.
  if (source.includes('override ready() {')) {
    const hasPropertyValuesImport = /\bPropertyValues\b/.test(source);
    source = source.replace(
        'override ready() {',
        'override firstUpdated(changedProperties: PropertyValues<this>) {');
    source = source.replace(
        'super.ready();', 'super.firstUpdated(changedProperties);');
    const LIT_IMPORT_END =
        /'(chrome:)?\/\/resources\/lit\/v3_0\/lit\.rollup\.js';/;
    if (!hasPropertyValuesImport) {
      source = source.replace(
          LIT_IMPORT_END,
          match => `${match}\nimport type {PropertyValues} from ${match}`);
    }
  }

  // Secondly, perform more complex transformations that require a parser and a
  // proper AST representation.

  const j = api.jscodeshift;
  const root = j(source);

  // Step7: Replace "foo: <Type>" shorthand with "foo: {type: <Type>}"
  root.find(j.Function, {key: {name: 'properties'}})
      .find(j.ObjectExpression)
      .forEach(p => {
        p.value.properties.forEach(property => {
          // Ignore properties that already use the non-shorthand Polymer
          // syntax.
          if (p.parentPath.value.type !== 'ReturnStatement') {
            return;
          }
          if (property.value.type === 'ObjectExpression') {
            return;
          }

          // Create replacement node.
          const expression = j.objectExpression([
            j.property(
                'init', j.identifier('type'),
                j.identifier(property.value.name)),
          ]);

          // Add replacement node to the tree.
          property.value = expression;
        });
      });

  // TODO(crbug.com/40943652): Make more AST transformations here.

  const outputOptions = {quote: 'single'};
  return root.toSource(outputOptions);
}
