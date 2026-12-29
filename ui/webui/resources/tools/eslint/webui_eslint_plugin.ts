// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {inlineEventHandler} from './inline_event_handler.js';
import {litElementExpressions} from './lit_element_bindings.js';
import {litElementInvalidInterface} from './lit_element_invalid_interface.js';
import {litElementStructureRule} from './lit_element_structure.js';
import {litElementTemplateStructure} from './lit_element_template_structure.js';
import {litMemberVisibility} from './lit_member_visibility.js';
import {litPropertyAccessorRule} from './lit_property_accessor.js';
import {litReactiveProperties} from './lit_reactive_properties.js';
import {litUseDollarSign} from './lit_use_dollar_sign.js';
import {litUseFireHelper} from './lit_use_fire_helper.js';
import {noAssertEqualsBoolean} from './no_assert_equals_boolean.js';
import {noMixedTypeAndValueImports} from './no_mixed_type_and_value_imports.js';
import {noReExports} from './no_re_exports.js';
import {noUnsafeI18nHtml} from './no_unsafe_i18n_html.js';
import {polymerPropertyClassMemberRule} from './polymer_property_class_member.js';
import {polymerPropertyDeclareRule} from './polymer_property_declare.js';
import {testClearDomInSetup} from './test_clear_dom_in_setup.js';
import {useAssertNotReachedCase} from './use_assert_not_reached_case.js';
import {webComponentMissingDeps} from './web_component_missing_deps.js';


const rules = {
  'inline-event-handler': inlineEventHandler,
  'lit-element-expressions': litElementExpressions,
  'lit-element-invalid-interface': litElementInvalidInterface,
  'lit-element-structure': litElementStructureRule,
  'lit-element-template-structure': litElementTemplateStructure,
  'lit-member-visibility': litMemberVisibility,
  'lit-property-accessor': litPropertyAccessorRule,
  'lit-reactive-properties': litReactiveProperties,
  'lit-use-dollar-sign': litUseDollarSign,
  'lit-use-fire-helper': litUseFireHelper,
  'no-assert-equals-boolean': noAssertEqualsBoolean,
  'no-mixed-type-and-value-imports': noMixedTypeAndValueImports,
  'no-re-exports': noReExports,
  'no-unsafe-i18n-html': noUnsafeI18nHtml,
  'polymer-property-class-member': polymerPropertyClassMemberRule,
  'polymer-property-declare': polymerPropertyDeclareRule,
  'test-clear-dom-in-setup': testClearDomInSetup,
  'use-assert-not-reached-case': useAssertNotReachedCase,
  'web-component-missing-deps': webComponentMissingDeps,
};

export default {rules};
