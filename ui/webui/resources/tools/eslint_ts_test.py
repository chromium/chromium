#!/usr/bin/env python3
# Copyright 2025 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

import eslint_ts
import json
import os
import tempfile
import shutil
import unittest

# Instructions on how to run these tests locally.
#    1) Build target //ui/webui/resources/tools:webui_resources_tools_python_unittests
#   2a) Run
#       ./out/<out_folder>/bin/run_webui_resources_tools_python_unittests \
#       -- eslint_ts_test.EslintTsTest
#   2b) Alternatively, on Linux these tests can be run directly by manually
#       setting the CHROMIUM_BUILD_DIRECTORY environment variable, for example
#       as follows:
#       CHROMIUM_BUILD_DIRECTORY=/absolute/path/to/output/folder/ \
#       python3 -m unittest eslint_ts_test.EslintTsTest

_HERE_DIR = os.path.dirname(__file__)
_BUILD_DIR = os.environ['CHROMIUM_BUILD_DIRECTORY']


class EslintTsTest(unittest.TestCase):
  _in_folder = os.path.join(_HERE_DIR, "tests", "eslint_ts")

  def setUp(self):
    self._out_dir = tempfile.mkdtemp(dir=self._in_folder)

  def tearDown(self):
    shutil.rmtree(self._out_dir)

  def _read_file(self, path):
    with open(path, "r", encoding="utf-8") as file:
      return file.read()

  def _run_test(
    self,
    in_files,
    enable_web_component_missing_deps=False,
    enable_webui_test_checks=False,
  ):
    config_base = os.path.join(
      _BUILD_DIR,
      "gen",
      "ui",
      "webui",
      "resources",
      "tools",
      "eslint",
      "eslint_ts.config_base.js",
    )
    orig_tsconfig_path = os.path.join(self._in_folder, "tsconfig.json")
    gen_lit_dir = os.path.join(
      os.path.abspath(_BUILD_DIR), "gen", "third_party", "lit", "v3_0"
    )
    rel_lit_path = os.path.relpath(gen_lit_dir, self._out_dir).replace(
      os.sep, "/"
    )
    tsconfig = os.path.join(self._out_dir, "tsconfig.json")
    with open(tsconfig, "w") as f:
      json.dump(
        {
          "extends": os.path.relpath(orig_tsconfig_path, self._out_dir).replace(
            os.sep, "/"
          ),
          "compilerOptions": {
            "paths": {
              "//resources/lit/v3_0/lit.rollup.js": [
                rel_lit_path + "/lit.d.ts"
              ],
              "//resources/cr_elements/i18n_html.js": [
                rel_lit_path + "/lit.d.ts"
              ],
              "third_party/lit/v3_0/lit.rollup.js": [
                rel_lit_path + "/lit.d.ts"
              ],
              "ui/webui/resources/tools/tests/eslint_ts/*": ["../*"],
            },
          },
        },
        f,
        indent=4,
      )

    custom_loader = os.path.join(_HERE_DIR, "eslint", "custom_loader.mjs")

    args = [
      "--in_folder",
      self._in_folder,
      "--out_folder",
      self._out_dir,
      "--config_base",
      os.path.relpath(config_base, self._out_dir).replace(os.sep, "/"),
      "--tsconfig",
      os.path.relpath(tsconfig, os.getcwd()).replace(os.sep, "/"),
      "--custom_loader_script",
      custom_loader,
      "--in_files",
      *in_files,
    ]

    if enable_web_component_missing_deps:
      args += ['--enable_web_component_missing_deps']
    if enable_webui_test_checks:
      args += ['--enable_webui_test_checks']

    eslint_ts.main(args)

  def testSuccess(self):
    self._run_test(["no_violations.ts", "lazy_load.ts"])
    actual_contents = self._read_file(
      os.path.join(self._out_dir, "eslint.config.mjs")
    )
    path_to_build_dir = os.path.relpath(_BUILD_DIR, self._out_dir).replace(
      os.sep, "/"
    )
    tsconfig = os.path.join(self._out_dir, "tsconfig.json")
    rel_tsconfig = os.path.relpath(tsconfig, os.getcwd()).replace(os.sep, "/")
    expected_contents = self._read_file(
      os.path.join(self._in_folder, "eslint_expected.config.mjs")
    )
    self.assertMultiLineEqual(
      expected_contents
      % {
        "path_to_build_dir": path_to_build_dir,
        "path_to_tsconfig": rel_tsconfig,
      },
      actual_contents,
    )

  def testError(self):
    with self.assertRaises(RuntimeError) as context:
      self._run_test(["with_violations.ts"])

    # Expected ESLint rule violation that should be part of the error output.
    _EXPECTED_STRING = "@typescript-eslint/require-await"
    self.assertTrue(_EXPECTED_STRING in str(context.exception))

  def testWebUiEslintPlugin_LitPropertyAccessor(self):
    with self.assertRaises(RuntimeError) as context:
      self._run_test(["with_webui_plugin_lit_violations.ts"])

    _EXPECTED_STRING = "@webui-eslint/lit-property-accessor"
    self.assertTrue(_EXPECTED_STRING in str(context.exception))

    _LOAD_TIME_DATA_BOOLEAN_ERROR = (
      "Property '%(propName)s' in class 'SomeElement' is initialized from a "
      "static loadTimeData boolean and should not be a reactive Lit property. "
      "Remove it from 'properties()', remove 'accessor', and mark it as "
      "'readonly' instead"
    )

    errors = [
      "Missing 'accessor' keyword when declaring Lit reactive property 'prop2' in class 'SomeElement'",
      "Unnecessary 'accessor' keyword when declaring regular (non Lit reactive) property 'prop3' in class 'SomeElement'",
      "Missing 'accessor' keyword when declaring Lit reactive property 'prop1' in class 'SomeOtherElement'",
      "Unnecessary 'accessor' keyword when declaring regular (non Lit reactive) property 'prop4' in class 'SomeOtherElement'",
      "Property type mismatch: propMismatchedString is declared as String reactive property but is typed as number",
      "Property type mismatch: propMismatchedNumber is declared as Number reactive property but is typed as string",
      "Missing class member declaration for Lit reactive property 'propMissingNumber'",
      _LOAD_TIME_DATA_BOOLEAN_ERROR % {'propName': 'propLoadTimeBoolean_'},
      _LOAD_TIME_DATA_BOOLEAN_ERROR
      % {'propName': 'propNegatedLoadTimeBoolean_'},
      _LOAD_TIME_DATA_BOOLEAN_ERROR
      % {'propName': 'propCompoundLoadTimeBoolean_'},
    ]
    non_errors = [
      "Property type mismatch: propEnumString is declared as String reactive property",
      "Property type mismatch: propEnumNumber is declared as Number reactive property",
      "Property type mismatch: propObjectType is declared as Object reactive property",
      _LOAD_TIME_DATA_BOOLEAN_ERROR
      % {'propName': 'propReadonlyLoadTimeBoolean_'},
      _LOAD_TIME_DATA_BOOLEAN_ERROR % {'propName': 'propPublicLoadTimeBoolean'},
      _LOAD_TIME_DATA_BOOLEAN_ERROR
      % {'propName': 'propReflectedLoadTimeBoolean_'},
      _LOAD_TIME_DATA_BOOLEAN_ERROR
      % {'propName': 'propNotifiedLoadTimeBoolean_'},
      _LOAD_TIME_DATA_BOOLEAN_ERROR
      % {'propName': 'propReassignedLoadTimeBoolean_'},
      _LOAD_TIME_DATA_BOOLEAN_ERROR % {'propName': 'propLoadTimeString_'},
      _LOAD_TIME_DATA_BOOLEAN_ERROR % {'propName': 'propLiteralBoolean_'},
      _LOAD_TIME_DATA_BOOLEAN_ERROR
      % {'propName': 'propOverriddenLoadTimeBoolean_'},
      _LOAD_TIME_DATA_BOOLEAN_ERROR
      % {'propName': 'propDynamicLoadTimeBoolean_'},
    ]
    for e in errors:
      self.assertTrue(e in str(context.exception))
    for e in non_errors:
      self.assertFalse(e in str(context.exception))

  def testWebUiEslintPlugin_PolymerPropertyDeclare(self):
    with self.assertRaises(RuntimeError) as context:
      self._run_test(["with_webui_plugin_polymer_violations.ts"])

    _EXPECTED_STRING = "@webui-eslint/polymer-property-declare"
    self.assertTrue(_EXPECTED_STRING in str(context.exception))
    errors = [
      "Missing 'declare' keyword when declaring Polymer property 'prop2' in class 'SomeElement'",
      "Unnecessary 'declare' keyword when declaring regular (non Polymer) property 'prop3' in class 'SomeElement'",
      "Missing 'declare' keyword when declaring Polymer property 'prop1' in class 'SomeOtherElement'",
      "Unnecessary 'declare' keyword when declaring regular (non Polymer) property 'prop4' in class 'SomeOtherElement'",
    ]
    for e in errors:
      self.assertTrue(e in str(context.exception))

  def testWebUiEslintPlugin_PolymerPropertyClassMember(self):
    with self.assertRaises(RuntimeError) as context:
      self._run_test(
        ["with_webui_plugin_polymer_property_class_member_violations.ts"]
      )

    _EXPECTED_STRING = "@webui-eslint/polymer-property-class-member"
    self.assertTrue(_EXPECTED_STRING in str(context.exception))
    errors = [
      "Polymer property 'prop3' in class 'SomeElement' must also be declared as a class member",
      "Polymer property 'prop1' in class 'SomeOtherElement' must also be declared as a class member",
    ]
    for e in errors:
      self.assertTrue(e in str(context.exception))

  def testWebUiEslintPlugin_WebComponentMissingDeps(self):
    with self.assertRaises(RuntimeError) as context:
      self._run_test(
        [
          "with_webui_plugin_web_component_missing_deps_violations.html.ts",
          "with_webui_plugin_web_component_missing_deps_violations_bar.html.ts",
          "with_webui_plugin_web_component_missing_deps_violations_foo.html.ts",
        ],
        enable_web_component_missing_deps=True,
      )

    _EXPECTED_STRING = "@webui-eslint/web-component-missing-deps"
    self.assertTrue(_EXPECTED_STRING in str(context.exception))

    _EXPECTED_ERROR = "Missing explicit import statement for '%(tagName)s' in the class definition file 'with_webui_plugin_web_component_missing_deps_violations.ts' or in 'lazy_load.ts'"

    # The following strings *should* appear in the error output since the
    # referenced dependencies are imported.
    errors = [
      _EXPECTED_ERROR % {'tagName': 'cr-icon-button'},
      _EXPECTED_ERROR % {'tagName': 'other-button1'},
      _EXPECTED_ERROR % {'tagName': 'other-button2'},
      # Testing missing dependencies check correctly identifies missing imports
      # in helper html.ts files.
      _EXPECTED_ERROR % {'tagName': 'cr-input'},
      _EXPECTED_ERROR % {'tagName': 'my-bar'},
    ]
    for e in errors:
      self.assertTrue(
        e in str(context.exception), f'Didn\'t find expected error: {e}'
      )

    # The following strings *should not* appear in the error output since the
    # referenced dependencies are imported.
    non_errors = [
      # Imported via cr_expand_button.js (testing exact matching between tag
      # name and corresponding import).
      _EXPECTED_ERROR % {'tagName': 'cr-expand-button'},
      # Imported via other_button.js (testing fuzzy matching between tag name
      # and corresponding import).
      _EXPECTED_ERROR % {'tagName': 'some-other-button'},
      # Imported via iron-list.js (testing special case for
      # third_party/polymer elements/ which use "-" instead of "_".
      _EXPECTED_ERROR % {'tagName': 'iron-list'},
      # Imported via lazy_load.js (testing lazy loading detection).
      _EXPECTED_ERROR % {'tagName': 'foo-bar'},
      # Testing dependencies correctly imported for helper template files are
      # not reported as missing.
      _EXPECTED_ERROR % {'tagName': 'cr-textarea'},
      _EXPECTED_ERROR % {'tagName': 'my-foo'},
    ]
    for e in non_errors:
      self.assertFalse(
        e in str(context.exception), f'Found unexpected error: {e}'
      )

  def testWebUiEslintPlugin_InlineEventHandler(self):
    with self.assertRaises(RuntimeError) as context:
      self._run_test(
        ["with_webui_plugin_inline_event_handler_violations.html.ts"]
      )

    _EXPECTED_STRING = "@webui-eslint/inline-event-handler"
    self.assertTrue(_EXPECTED_STRING in str(context.exception))

    _EXPECTED_ERROR = "Inline event handler for event '%(eventName)s' found on element '%(tagName)s'. Do not use inline arrow functions in templates"

    # The following strings *should* appear in the error output since the events
    # have inline lambda event handlers.
    errors = [
      _EXPECTED_ERROR
      % {
        'eventName': 'click',
        'tagName': 'cr-icon-button',
      },
      _EXPECTED_ERROR
      % {
        'eventName': 'input',
        'tagName': 'cr-input',
      },
      _EXPECTED_ERROR
      % {
        'eventName': 'focus',
        'tagName': 'cr-button',
      },
      _EXPECTED_ERROR
      % {
        'eventName': 'animationend',
        'tagName': 'div',
      },
    ]
    for e in errors:
      self.assertTrue(
        e in str(context.exception), f'Didn\'t find expected error: {e}'
      )

    # The following strings *should not* appear in the error output since the
    # event handlers are correctly bound to protected methods.
    non_errors = [
      _EXPECTED_ERROR
      % {
        'eventName': 'change',
        'tagName': 'select',
      },
      _EXPECTED_ERROR
      % {
        'eventName': 'blur',
        'tagName': 'cr-button',
      },
    ]
    for e in non_errors:
      self.assertFalse(
        e in str(context.exception), f'Found unexpected error: {e}'
      )

  def testWebUiEslintPlugin_LitElementStructure(self):
    with self.assertRaises(RuntimeError) as context:
      self._run_test(["with_webui_plugin_lit_element_structure_violations.ts"])

    # Expected ESLint rule violation that should be part of the error output.
    _EXPECTED_STRING = "@webui-eslint/lit-element-structure"
    self.assertTrue(_EXPECTED_STRING in str(context.exception))

    _EXPECTED_INCONSISTENT_METHOD_DEFINITION_ORDER_ERROR = "Inconsistent method definition order in class %(className)s. Expected %(expectedOrder)s, found %(actualOrder)s"
    _EXPECTED_INCORRECT_CLASS_NAME_SUFFIX_ERROR = (
      'Class name \'%(className)s\' should end with the \'Element\' suffix'
    )
    _EXPECTED_INCONSISTENT_CLASS_NAME_ERROR = (
      'Naming of class/dom pair %(className)s ↔ %(domName)s is inconsistent'
    )
    _EXPECTED_INCORRECT_DOM_NAME_SUFFIX_ERROR = (
      'DOM name \'%(domName)s\' should not end with the \'-element\' suffix'
    )
    _EXPECTED_MISSING_CUSTOM_ELEMENTS_DEFINE_ERROR = (
      "Missing customElements.define(%(className)s.is, %(className)s) call"
    )
    _EXPECTED_MISSING_STATIC_GET_IS_ERROR = (
      "Missing 'static get is() {...}' for web component class %(className)s"
    )
    _EXPECTED_MISSING_SUPER_CALLS_ERROR = "Missing superclass calls for lifecycle method(s) %(lifecycleMethods)s in class %(className)s"
    _EXPECTED_MISSING_TAG_NAME_REGISTRATION_ERROR = "Tag/class name pair registration to HTMLElementTagNameMap interface missing for %(domName)s ↔ %(className)s"
    _EXPECTED_MISSING_CUSTOM_EVENT_TYPE_PARAMETER_ERROR = "Missing CustomEvent type parameter for %(type)s '%(name)s' (use CustomEvent<void> or CustomEvent<SomeType>)"
    _EXPECTED_INVALID_DOLLAR_SIGN_PROPERTY_ERROR = "Optional or nullable property '%(propertyName)s' is not allowed on the '$' interface of '%(className)s'. Elements accessed via '$' are expected to always exist in the DOM"
    _EXPECTED_NO_CONSTRUCTOR_PARAMS_ERROR = "Constructor in CrLitElement subclass %(className)s must not accept parameters"
    _EXPECTED_EMPTY_PROPERTIES_GETTER_ERROR = "Unnecessary empty 'properties()' getter in class %(className)s. Remove it if the element has no reactive properties"
    _EXPECTED_EMPTY_LIFECYCLE_METHOD_ERROR = "Unnecessary empty lifecycle method '%(methodName)s' in class %(className)s"
    _EXPECTED_NO_NEW_CR_LIT_ELEMENT_ERROR = "Do not instantiate CrLitElement subclass '%(className)s' using 'new'. Use document.createElement() or an HTML template instead"

    super_call_required_methods = [
      'connectedCallback',
      'disconnectedCallback',
      'willUpdate',
      'firstUpdated',
      'updated',
    ]

    # The following strings *should* appear in the error output.
    errors = [
      # Case 1.1
      _EXPECTED_MISSING_STATIC_GET_IS_ERROR
      % {
        'className': 'TestError1Element',
      },
      _EXPECTED_MISSING_CUSTOM_ELEMENTS_DEFINE_ERROR
      % {
        'className': 'TestError1Element',
      },
      # Case 1.2
      _EXPECTED_MISSING_TAG_NAME_REGISTRATION_ERROR
      % {'className': 'TestError2Element', 'domName': 'test-error2'},
      _EXPECTED_MISSING_CUSTOM_ELEMENTS_DEFINE_ERROR
      % {
        'className': 'TestError2Element',
      },
      # Case 1.3
      _EXPECTED_MISSING_CUSTOM_ELEMENTS_DEFINE_ERROR
      % {
        'className': 'TestError3Element',
      },
      # Case 1.4
      _EXPECTED_MISSING_TAG_NAME_REGISTRATION_ERROR
      % {
        'className': 'TestError4Element',
        'domName': 'test-error4',
      },
      # Case 1.5
      _EXPECTED_MISSING_SUPER_CALLS_ERROR
      % {
        'className': 'TestError5Element',
        'lifecycleMethods': ', '.join(super_call_required_methods),
      },
      # Case 1.6
      _EXPECTED_INCORRECT_DOM_NAME_SUFFIX_ERROR
      % {
        'domName': 'test-error6-element',
      },
      _EXPECTED_INCONSISTENT_METHOD_DEFINITION_ORDER_ERROR
      % {
        'className': 'TestError6Element',
        'expectedOrder': '[is, styles, render, properties, constructor, connectedCallback, disconnectedCallback, willUpdate, firstUpdated, updated]',
        'actualOrder': '[render, styles, is, properties, disconnectedCallback, connectedCallback, constructor, willUpdate, updated, firstUpdated]',
      },
      _EXPECTED_EMPTY_PROPERTIES_GETTER_ERROR
      % {
        'className': 'TestError6Element',
      },
      _EXPECTED_EMPTY_LIFECYCLE_METHOD_ERROR
      % {
        'className': 'TestError6Element',
        'methodName': 'disconnectedCallback',
      },
      _EXPECTED_EMPTY_LIFECYCLE_METHOD_ERROR
      % {
        'className': 'TestError6Element',
        'methodName': 'connectedCallback',
      },
      _EXPECTED_EMPTY_LIFECYCLE_METHOD_ERROR
      % {
        'className': 'TestError6Element',
        'methodName': 'willUpdate',
      },
      _EXPECTED_EMPTY_LIFECYCLE_METHOD_ERROR
      % {
        'className': 'TestError6Element',
        'methodName': 'updated',
      },
      _EXPECTED_EMPTY_LIFECYCLE_METHOD_ERROR
      % {
        'className': 'TestError6Element',
        'methodName': 'firstUpdated',
      },
      _EXPECTED_MISSING_CUSTOM_EVENT_TYPE_PARAMETER_ERROR
      % {
        'type': 'function parameter',
        'name': 'someEvent',
      },
      _EXPECTED_MISSING_CUSTOM_EVENT_TYPE_PARAMETER_ERROR
      % {
        'type': 'variable',
        'name': '_otherEvent',
      },
      # Case 1.7
      _EXPECTED_INCORRECT_CLASS_NAME_SUFFIX_ERROR
      % {
        'className': 'TestError7ElementFoo',
      },
      # Case 1.8
      _EXPECTED_INCORRECT_CLASS_NAME_SUFFIX_ERROR
      % {
        'className': 'TestError8ElementFoo',
      },
      # Case 1.9
      _EXPECTED_INCORRECT_CLASS_NAME_SUFFIX_ERROR
      % {
        'className': 'TestError9ElementFoo',
      },
      # Case 1.10
      _EXPECTED_INCORRECT_CLASS_NAME_SUFFIX_ERROR
      % {
        'className': 'TestError10ElementFoo',
      },
      # Case 1.11
      _EXPECTED_INCONSISTENT_CLASS_NAME_ERROR
      % {
        'className': 'TestError11Element',
        'domName': 'test-other-error11',
      },
      # Case 1.12
      _EXPECTED_INVALID_DOLLAR_SIGN_PROPERTY_ERROR
      % {
        'className': 'TestError12Element',
        'propertyName': 'optionalBtn',
      },
      _EXPECTED_INVALID_DOLLAR_SIGN_PROPERTY_ERROR
      % {
        'className': 'TestError12Element',
        'propertyName': 'nullableBtn',
      },
      _EXPECTED_INVALID_DOLLAR_SIGN_PROPERTY_ERROR
      % {
        'className': 'TestError12Element',
        'propertyName': 'undefinableBtn',
      },
      # Case 1.13
      _EXPECTED_MISSING_SUPER_CALLS_ERROR
      % {
        'className': 'TestError13Mixin',
        'lifecycleMethods': 'disconnectedCallback, connectedCallback',
      },
      _EXPECTED_INCONSISTENT_METHOD_DEFINITION_ORDER_ERROR
      % {
        'className': 'TestError13Mixin',
        'expectedOrder': '[connectedCallback, disconnectedCallback]',
        'actualOrder': '[disconnectedCallback, connectedCallback]',
      },
      # Case 1.14
      _EXPECTED_INCORRECT_CLASS_NAME_SUFFIX_ERROR
      % {
        'className': 'TestError14ElementFoo',
      },
      # Case 1.15
      _EXPECTED_NO_CONSTRUCTOR_PARAMS_ERROR
      % {
        'className': 'TestError15Element',
      },
      # Case 1.16
      _EXPECTED_NO_NEW_CR_LIT_ELEMENT_ERROR
      % {
        'className': 'TestError15Element',
      },
    ]
    for e in errors:
      self.assertTrue(
        e in str(context.exception), f'Didn\'t find expected error: {e}'
      )

    # The following strings *should not* appear in the error output.
    non_errors = [
      # Case 1.13 (non-applicable checks on mixins)
      _EXPECTED_MISSING_STATIC_GET_IS_ERROR % {'className': 'TestError13Mixin'},
      _EXPECTED_MISSING_CUSTOM_ELEMENTS_DEFINE_ERROR
      % {'className': 'TestError13Mixin'},
      _EXPECTED_INCORRECT_CLASS_NAME_SUFFIX_ERROR
      % {'className': 'TestError13Mixin'},
      # Case 2.1
      _EXPECTED_MISSING_STATIC_GET_IS_ERROR
      % {'className': 'TestNoError1Element'},
      _EXPECTED_MISSING_TAG_NAME_REGISTRATION_ERROR
      % {
        'className': 'TestNoError1Element',
        'domName': 'test-no-error1',
      },
      _EXPECTED_MISSING_CUSTOM_ELEMENTS_DEFINE_ERROR
      % {'className': 'TestNoError1Element'},
      _EXPECTED_MISSING_SUPER_CALLS_ERROR
      % {
        'className': 'TestNoError1Element',
        'lifecycleMethods': ', '.join(super_call_required_methods),
      },
      _EXPECTED_INCORRECT_CLASS_NAME_SUFFIX_ERROR
      % {
        'className': 'TestNoError1Element',
      },
      # Case 2.2
      _EXPECTED_MISSING_STATIC_GET_IS_ERROR
      % {'className': 'TestNoError2Element'},
      _EXPECTED_MISSING_TAG_NAME_REGISTRATION_ERROR
      % {
        'className': 'TestNoError2Element',
        'domName': 'test-no-error2',
      },
      _EXPECTED_MISSING_CUSTOM_ELEMENTS_DEFINE_ERROR
      % {'className': 'TestNoError2Element'},
      _EXPECTED_MISSING_SUPER_CALLS_ERROR
      % {
        'className': 'TestNoError2Element',
        'lifecycleMethods': ', '.join(super_call_required_methods),
      },
      _EXPECTED_INCORRECT_CLASS_NAME_SUFFIX_ERROR
      % {
        'className': 'TestNoError2Element',
      },
      # Case 2.3
      _EXPECTED_INCORRECT_DOM_NAME_SUFFIX_ERROR
      % {
        'domName': 'test-no-error3',
      },
      _EXPECTED_MISSING_STATIC_GET_IS_ERROR
      % {
        'className': 'TestNoError3Element',
      },
      _EXPECTED_MISSING_TAG_NAME_REGISTRATION_ERROR
      % {
        'className': 'TestNoError3Element',
        'domName': 'test-no-error3',
      },
      _EXPECTED_MISSING_CUSTOM_ELEMENTS_DEFINE_ERROR
      % {
        'className': 'TestNoError3Element',
      },
      _EXPECTED_MISSING_SUPER_CALLS_ERROR
      % {
        'className': 'TestNoError3Element',
        'lifecycleMethods': ', '.join(super_call_required_methods),
      },
      _EXPECTED_INCONSISTENT_METHOD_DEFINITION_ORDER_ERROR
      % {
        'className': 'TestNoError3Element',
        'expectedOrder': '[is, styles, render, properties, constructor, connectedCallback, disconnectedCallback, willUpdate, firstUpdated, updated]',
        'actualOrder': '',
      },
      _EXPECTED_EMPTY_PROPERTIES_GETTER_ERROR
      % {
        'className': 'TestNoError3Element',
      },
      _EXPECTED_EMPTY_LIFECYCLE_METHOD_ERROR
      % {
        'className': 'TestNoError3Element',
        'methodName': 'connectedCallback',
      },
      _EXPECTED_EMPTY_LIFECYCLE_METHOD_ERROR
      % {
        'className': 'TestNoError3Element',
        'methodName': 'disconnectedCallback',
      },
      _EXPECTED_EMPTY_LIFECYCLE_METHOD_ERROR
      % {
        'className': 'TestNoError3Element',
        'methodName': 'willUpdate',
      },
      _EXPECTED_EMPTY_LIFECYCLE_METHOD_ERROR
      % {
        'className': 'TestNoError3Element',
        'methodName': 'firstUpdated',
      },
      _EXPECTED_EMPTY_LIFECYCLE_METHOD_ERROR
      % {
        'className': 'TestNoError3Element',
        'methodName': 'updated',
      },
      _EXPECTED_NO_CONSTRUCTOR_PARAMS_ERROR
      % {
        'className': 'TestNoError3Element',
      },
      _EXPECTED_INCORRECT_CLASS_NAME_SUFFIX_ERROR
      % {
        'className': 'TestNoError3Element',
      },
      _EXPECTED_INCONSISTENT_CLASS_NAME_ERROR
      % {
        'className': 'TestNoError3Element',
        'domName': 'test-no-error3',
      },
      _EXPECTED_MISSING_CUSTOM_EVENT_TYPE_PARAMETER_ERROR
      % {
        'type': 'function parameter',
        'name': 'someEvent2',
      },
      _EXPECTED_MISSING_CUSTOM_EVENT_TYPE_PARAMETER_ERROR
      % {
        'type': 'variable',
        'name': '_otherEvent2',
      },
      # Case 2.4
      _EXPECTED_INCORRECT_CLASS_NAME_SUFFIX_ERROR
      % {
        'className': 'TestNoError4Element',
      },
      # Case 2.5
      _EXPECTED_NO_CONSTRUCTOR_PARAMS_ERROR
      % {
        'className': 'TestNoError5Mixin',
      },
      # Case 2.6
      _EXPECTED_NO_NEW_CR_LIT_ELEMENT_ERROR
      % {
        'className': 'TestNoError2Element',
      },
      _EXPECTED_NO_NEW_CR_LIT_ELEMENT_ERROR
      % {
        'className': 'TestNoError3Element',
      },
    ]
    for e in non_errors:
      self.assertFalse(
        e in str(context.exception), f'Found unexpected error: {e}'
      )

  def testWebUiEslintPlugin_LitElementStructure_HtmlImport(self):
    for test_file in [
      "with_webui_plugin_lit_element_structure_html_import_violations.ts",
      "with_webui_plugin_lit_element_structure_html_import_repo_path_violations.ts",
    ]:
      with self.assertRaises(RuntimeError) as context:
        self._run_test([test_file])

      _EXPECTED_STRING = "@webui-eslint/lit-element-structure"
      self.assertTrue(_EXPECTED_STRING in str(context.exception))

      error = (
        'Found import of html in file containing a CrLitElement subclass '
        'definition. Templates for CrLitElement subclasses belong in the '
        '.html.ts template file, not the class definition file'
      )
      self.assertTrue(error in str(context.exception))

  def testWebUiEslintPlugin_LitElementIncorrectFilenameSuffixCheck(self):
    with self.assertRaises(RuntimeError) as context:
      self._run_test(
        ["with_webui_plugin_violations_incorrect_filename_suffix_element.ts"]
      )

    # Expected ESLint rule violation that should be part of the error output.
    _EXPECTED_STRING = "@webui-eslint/lit-element-structure"
    self.assertTrue(_EXPECTED_STRING in str(context.exception))

    _EXPECTED_INCORRECT_FILE_NAME_SUFFIX_ERROR = (
      "File name '%(filename)s' should not end with the '_element' suffix"
    )
    error = _EXPECTED_INCORRECT_FILE_NAME_SUFFIX_ERROR % {
      'filename': 'with_webui_plugin_violations_incorrect_filename_suffix_element.ts',
    }
    self.assertTrue(
      error in str(context.exception), f'Didn\'t find expected error: {error}'
    )

  def testWebUiEslintPlugin_LitElementInconsistentFilenameCheck(self):
    with self.assertRaises(RuntimeError) as context:
      self._run_test(["with_webui_plugin_violations_inconsistent_file_name.ts"])

    # Expected ESLint rule violation that should be part of the error output.
    _EXPECTED_STRING = "@webui-eslint/lit-element-structure"
    self.assertTrue(_EXPECTED_STRING in str(context.exception))

    _EXPECTED_INCONSISTENT_FILE_NAME_ERROR = "Naming of file/%(referenceType)s pair %(filename)s ↔ %(referenceName)s is inconsistent"
    error = _EXPECTED_INCONSISTENT_FILE_NAME_ERROR % {
      'filename': 'with_webui_plugin_violations_inconsistent_file_name.ts',
      'referenceType': 'DOM',
      'referenceName': 'inconsistent-filename',
    }
    self.assertTrue(
      error in str(context.exception), f'Didn\'t find expected error: {error}'
    )

  def testWebUiEslintPlugin_LitElementTemplateStructure(self):
    with self.assertRaises(RuntimeError) as context:
      self._run_test(
        ["with_webui_plugin_lit_element_template_structure_violations.html.ts"]
      )

    _EXPECTED_STRING = "@webui-eslint/lit-element-template-structure"
    self.assertTrue(_EXPECTED_STRING in str(context.exception))

    _ALIASED_HTML_IMPORT_ERROR = (
      "Aliased html import '%(localName)s' found in the HTML template file. "
      "Import html without an alias (e.g. 'import {html} from ...')"
    )

    _FOR_STATEMENT_ERROR = "For loop found in getHtml() method. Use Array#map() to render the same HTML for an array of items, and delegate more complex logic to the class definition file"

    _IF_STATEMENT_ERROR = "If statement found in getHtml() method. Use ternary statements for conditional rendering, and delegate more complex logic to the class definition file"

    _SWITCH_STATEMENT_ERROR = (
      "Switch statement found in getHtml() method. Use ternary statements "
      "for conditional rendering, and delegate more complex logic to the "
      "class definition file"
    )

    _ARROW_RETURN_ERROR = (
      "Arrow function in template returning Lit HTML must return a single "
      "tagged template literal directly, i.e. '(item) => html`<template>`'"
    )

    _UNNECESSARY_NESTED_HTML_ERROR = (
      "Unnecessary nested html`...` tagged template literal found inside "
      "template expression. Inline the HTML directly into the parent template"
    )

    _FUNCTION_DEFINITION_ERROR = "Extra function definition '%(functionName)s' found in the HTML template file. Complex logic should be delegated to the class definition file. Standalone/separate chunks of templates may need a dedicated custom element"

    _VARIABLE_DECLARATION_ERROR = "Local (const/let) variable '%(variableName)s' found in the HTML template file. Logic should be delegated to the class definition file"

    _INCORRECT_EVENT_LISTENER_NAME_ERROR = "Incorrect event listener naming found for event '%(eventName)s'. Rename '%(listenerName)s' to follow the '%(suggestedListenerName)s' pattern"

    # The following strings *should* appear in the error output.
    errors = [
      _ALIASED_HTML_IMPORT_ERROR % {'localName': '_i18nHtml'},
      _ALIASED_HTML_IMPORT_ERROR % {'localName': '_litHtml'},
      _FOR_STATEMENT_ERROR,
      _IF_STATEMENT_ERROR,
      _SWITCH_STATEMENT_ERROR,
      _ARROW_RETURN_ERROR,
      _UNNECESSARY_NESTED_HTML_ERROR,
      _FUNCTION_DEFINITION_ERROR % {'functionName': 'computeProgress'},
      _FUNCTION_DEFINITION_ERROR % {'functionName': 'getButtonHtml'},
      _FUNCTION_DEFINITION_ERROR % {'functionName': 'getSpinnerDiv'},
      _VARIABLE_DECLARATION_ERROR % {'variableName': 'INPUT_MAX_LENGTH'},
      _VARIABLE_DECLARATION_ERROR % {'variableName': 'input'},
      _VARIABLE_DECLARATION_ERROR % {'variableName': 'titleClass'},
      _VARIABLE_DECLARATION_ERROR % {'variableName': 'messagesToRender'},
      _INCORRECT_EVENT_LISTENER_NAME_ERROR
      % {
        'eventName': 'click',
        'suggestedListenerName': 'on<OptionalContext>Click_',
        'listenerName': 'click_',
      },
    ]
    for e in errors:
      self.assertTrue(
        e in str(context.exception), f'Didn\'t find expected error: {e}'
      )
    self.assertEqual(3, str(context.exception).count(_ARROW_RETURN_ERROR))

    # The following strings *should not* appear in the error output.
    non_errors = [
      # Unaliased html import is allowed.
      _ALIASED_HTML_IMPORT_ERROR % {'localName': 'html'},
      # getHtml() declaration is allowed.
      _FUNCTION_DEFINITION_ERROR % {'functionName': 'getHtml'},
      _INCORRECT_EVENT_LISTENER_NAME_ERROR
      % {
        'eventName': 'focus',
        'suggestedListenerName': 'on<OptionalContext>Focus_',
        'listenerName': 'onFocus_',
      },
    ]
    for e in non_errors:
      self.assertFalse(
        e in str(context.exception), f'Found unexpected error: {e}'
      )

  def testWebUiEslintPlugin_LitElementTemplateStructure_InvalidReturn(self):
    with self.assertRaises(RuntimeError) as context:
      self._run_test(
        [
          "with_webui_plugin_lit_element_template_structure_invalid_return_violations.html.ts"
        ]
      )

    _EXPECTED_STRING = "@webui-eslint/lit-element-template-structure"
    self.assertTrue(
      _EXPECTED_STRING in str(context.exception),
      f"Exception was: {context.exception}",
    )

    _INVALID_GET_HTML_RETURN_ERROR = "getHtml() function does not return a tagged template literal. Use the following format: 'return html`<all template and template logic goes here>`;'"

    self.assertTrue(
      _INVALID_GET_HTML_RETURN_ERROR in str(context.exception),
      f"Didn't find expected error: {_INVALID_GET_HTML_RETURN_ERROR}",
    )

  def testWebUiEslintPlugin_LitElementTemplateStructure_Ternaries(self):
    with self.assertRaises(RuntimeError) as context:
      self._run_test(
        [
          "with_webui_plugin_lit_element_template_structure_ternary_violations.html.ts"
        ]
      )

    _EXPECTED_STRING = "@webui-eslint/lit-element-template-structure"
    self.assertTrue(
      _EXPECTED_STRING in str(context.exception),
      f"Exception was: {context.exception}",
    )

    _INVALID_TERNARY_CONSEQUENT_ERROR = "Ternary operator in template must return a tagged template literal (html`...`) in its true branch. Invert the condition if necessary"
    self.assertEqual(
      2,
      str(context.exception).count(_INVALID_TERNARY_CONSEQUENT_ERROR),
      f"Didn't find 2 occurrences of: {_INVALID_TERNARY_CONSEQUENT_ERROR}",
    )

    _INVALID_TERNARY_ALTERNATE_ERROR = "Ternary operator in template must return a tagged template literal (html`...`). Nested ternaries should be within the literal, i.e. '${cond1 ? html`<template>` : html`${cond2 ? html`<template>` : ''}`}'"
    self.assertEqual(
      2,
      str(context.exception).count(_INVALID_TERNARY_ALTERNATE_ERROR),
      f"Didn't find 2 occurrences of: {_INVALID_TERNARY_ALTERNATE_ERROR}",
    )

  def testWebUiEslintPlugin_LitElementTemplateStructure_LoopVariables(self):
    with self.assertRaises(RuntimeError) as context:
      self._run_test(
        [
          "with_webui_plugin_lit_element_template_structure_loop_violations.html.ts"
        ]
      )

    _EXPECTED_STRING = "@webui-eslint/lit-element-template-structure"
    self.assertTrue(
      _EXPECTED_STRING in str(context.exception),
      f"Exception was: {context.exception}",
    )

    _LOOP_VAR_ERROR = "Loop variable '%(variableName)s' in non-nested template loop should be named 'item' (or '_item' / '_' if unused)"
    _LOOP_INDEX_ERROR = "Loop index variable '%(variableName)s' in non-nested template loop should be named 'index' (or '_index' / '_' if unused)"
    _SHADOWED_VAR_ERROR = "Nested loop variable '%(variableName)s' shadows an enclosing loop variable. Use a distinct name to avoid confusion"

    output = str(context.exception)
    expected_errors = [
      _LOOP_VAR_ERROR % {'variableName': 'entry'},
      _LOOP_INDEX_ERROR % {'variableName': 'idx'},
      _LOOP_VAR_ERROR % {'variableName': '_entry'},
      _LOOP_INDEX_ERROR % {'variableName': '_i'},
      _LOOP_VAR_ERROR % {'variableName': 'badFnItem'},
      _LOOP_VAR_ERROR % {'variableName': 'outerWithTextMap'},
      _LOOP_VAR_ERROR % {'variableName': 'row'},
      _LOOP_INDEX_ERROR % {'variableName': 'i'},
      _LOOP_VAR_ERROR % {'variableName': 'badAsyncItem'},
      _LOOP_INDEX_ERROR % {'variableName': 'badAsyncIdx'},
      _SHADOWED_VAR_ERROR % {'variableName': 'item'},
      _SHADOWED_VAR_ERROR % {'variableName': 'index'},
      _SHADOWED_VAR_ERROR % {'variableName': 'asyncOuter'},
    ]
    for e in expected_errors:
      self.assertTrue(e in output, f"Didn't find expected error: {e}\n{output}")

    self.assertEqual(2, output.count(_LOOP_VAR_ERROR % {'variableName': 'row'}))

    non_errors = [
      _LOOP_VAR_ERROR % {'variableName': 'group'},
      _LOOP_INDEX_ERROR % {'variableName': 'groupIndex'},
      _LOOP_VAR_ERROR % {'variableName': 'child'},
      _LOOP_INDEX_ERROR % {'variableName': 'childIndex'},
      _LOOP_VAR_ERROR % {'variableName': 'subItem'},
      _LOOP_VAR_ERROR % {'variableName': 'labelItem'},
      _LOOP_VAR_ERROR % {'variableName': 'c'},
      _LOOP_VAR_ERROR % {'variableName': 'nestedDestructured'},
      _LOOP_VAR_ERROR % {'variableName': 'nestedEmpty'},
      _LOOP_VAR_ERROR % {'variableName': 'outerWithUnusedIndex'},
      _LOOP_VAR_ERROR % {'variableName': 'innerWithUnusedIndex'},
      _SHADOWED_VAR_ERROR % {'variableName': '_index'},
      _LOOP_VAR_ERROR % {'variableName': 'item'},
      _LOOP_VAR_ERROR % {'variableName': '_item'},
      _LOOP_VAR_ERROR % {'variableName': '_'},
      _LOOP_INDEX_ERROR % {'variableName': 'index'},
      _LOOP_INDEX_ERROR % {'variableName': '_index'},
      _LOOP_INDEX_ERROR % {'variableName': '_'},
    ]
    for e in non_errors:
      self.assertFalse(e in output, f"Found unexpected error: {e}\n{output}")

  def testWebUiEslintPlugin_LitReactiveProperties(self):
    with self.assertRaises(RuntimeError) as context:
      self._run_test(
        [
          "with_webui_plugin_lit_reactive_properties_violations.html.ts",
          "with_webui_plugin_lit_reactive_properties_violations.ts",
        ]
      )

    _EXPECTED_STRING = "@webui-eslint/lit-reactive-properties"
    self.assertTrue(_EXPECTED_STRING in str(context.exception))

    errors = [
      "Missing Lit reactive property declaration for property 'propNotInProperties' in class 'SomeFooElement'",
      "'get' syntax in Lit HTML templates is disallowed, encountered a getter for 'getterProp' in class 'SomeFooElement'",
    ]
    non_errors = [
      "mixinString is referenced in the HTML template for SomeFooElement",
      "propInProperties is referenced in the HTML template for SomeFooElement",
      "Missing Lit reactive property declaration for property 'readonlyProp' in class 'SomeFooElement'",
    ]
    for e in errors:
      self.assertTrue(
        e in str(context.exception), f'Didn\'t find expected error: {e}'
      )
    for e in non_errors:
      self.assertFalse(
        e in str(context.exception), f'Found unexpected error: {e}'
      )

  def testWebUiEslintPlugin_LitElementInvalidInterface(self):
    with self.assertRaises(RuntimeError) as context:
      self._run_test(
        [
          "with_webui_plugin_lit_element_invalid_interface_violations.ts",
          "with_webui_plugin_lit_element_invalid_interface_violations.html.ts",
          "with_webui_plugin_lit_element_invalid_interface_violations_no_template_file.ts",
        ]
      )

    _EXPECTED_STRING = "@webui-eslint/lit-element-invalid-interface"
    self.assertTrue(_EXPECTED_STRING in str(context.exception))

    _INCORRECT_NOTATION_ERROR = "Use camelCase identifiers, not dash-case literals, for DOM ids in the interface. Change %(incorrectIdentifier)s to %(suggestedName)s in the interface for %(className)s"

    _MISSING_ID_ERROR = "Id '%(domId)s' is listed in the interface definition for %(className)s, but no element with that ID was found in the template file 'with_webui_plugin_lit_element_invalid_interface_violations.html.ts'"

    _MISSING_ID_NO_TEMPLATE_ERROR = "Id '%(domId)s' is listed in the interface definition for %(className)s, but no element with that ID was found in the template"

    _CONDITIONAL_ID_ERROR = "Id '%(domId)s' is listed in the interface definition for %(className)s, but the element is conditionally rendered in the template file 'with_webui_plugin_lit_element_invalid_interface_violations.html.ts'"

    _CONDITIONAL_ID_NO_TEMPLATE_ERROR = "Id '%(domId)s' is listed in the interface definition for %(className)s, but the element is conditionally rendered in the template"
    # The following strings *should* appear in the error output.
    errors = [
      _INCORRECT_NOTATION_ERROR
      % {
        'incorrectIdentifier': '\'three\'',
        'suggestedName': 'three',
        'className': 'MyDummyElement',
      },
      _INCORRECT_NOTATION_ERROR
      % {
        'incorrectIdentifier': '\'four-four\'',
        'suggestedName': 'fourFour',
        'className': 'MyDummyElement',
      },
      _MISSING_ID_ERROR
      % {
        'domId': 'doesNotExist',
        'className': 'MyDummyElement',
      },
      _MISSING_ID_NO_TEMPLATE_ERROR
      % {
        'domId': 'doesNotExistTest',
        'className': 'MyDummyTestElement',
      },
      _CONDITIONAL_ID_ERROR
      % {
        'domId': 'conditionalOne',
        'className': 'MyDummyElement',
      },
      _CONDITIONAL_ID_NO_TEMPLATE_ERROR
      % {
        'domId': 'conditionalTwo',
        'className': 'MyDummyTestElement',
      },
    ]
    for e in errors:
      self.assertTrue(
        e in str(context.exception), f'Didn\'t find expected error: {e}'
      )

    # The following strings *should not* appear in the error output.
    non_errors = [
      _INCORRECT_NOTATION_ERROR
      % {
        'incorrectIdentifier': 'one',
        'suggestedName': 'one',
        'className': 'MyDummyElement',
      },
      _INCORRECT_NOTATION_ERROR
      % {
        'incorrectIdentifier': 'two',
        'suggestedName': 'two',
        'className': 'MyDummyElement',
      },
      _INCORRECT_NOTATION_ERROR
      % {
        'incorrectIdentifier': 'one',
        'suggestedName': 'one',
        'className': 'MyDummyTestElement',
      },
      _INCORRECT_NOTATION_ERROR
      % {
        'incorrectIdentifier': 'two',
        'suggestedName': 'two',
        'className': 'MyDummyTestElement',
      },
      _MISSING_ID_ERROR
      % {
        'domId': 'one',
        'className': 'MyDummyElement',
      },
      _MISSING_ID_NO_TEMPLATE_ERROR
      % {
        'domId': 'one',
        'className': 'MyDummyTestElement',
      },
      _MISSING_ID_ERROR
      % {
        'domId': 'two',
        'className': 'MyDummyElement',
      },
      _MISSING_ID_NO_TEMPLATE_ERROR
      % {
        'domId': 'two',
        'className': 'MyDummyTestElement',
      },
    ]
    for e in non_errors:
      self.assertFalse(
        e in str(context.exception), f'Found unexpected error: {e}'
      )

  def testWebUiEslintPlugin_LitElementBindings(self):
    with self.assertRaises(RuntimeError) as context:
      self._run_test(
        [
          "with_webui_plugin_lit_element_bindings_violations.ts",
          "with_webui_plugin_lit_element_bindings_violations.html.ts",
          "with_webui_plugin_lit_element_bindings_violations_child.ts",
        ]
      )

    _EXPECTED_STRING = "@webui-eslint/lit-element-expressions"
    self.assertTrue(_EXPECTED_STRING in str(context.exception))

    _INCORRECT_ATTRIBUTE_ERROR = "Incorrect assignment to property '%(propertyName)s' using attribute expression '%(attributeName)s='. Object/Array Lit properties can only be initialized with property expressions. Change to '%(propertyExpression)s' instead, or update the property's type if Object/Array is not accurate"

    _INCORRECT_BOOLEAN_ERROR = "Incorrect assignment to property '%(propertyName)s' using boolean attribute expression '?%(attributeName)s='. Boolean attribute expressions should only be assigned to boolean properties. To bind to the truthiness of '%(propertyName)s', convert it to a boolean using '!!'"

    _NO_TRUE_BINDING_ERROR = "Boolean attribute '%(attributeName)s' does not need to be bound to '${true}'. Use either '%(attributeName)s' or '.%(propertyName)s=\"${true}\"' instead"

    _NO_FALSE_BINDING_ERROR = "Incorrect assignment to boolean attribute expression '?%(attributeName)s=' using '${false}'. Use property binding '.%(propertyName)s=\"${false}\"' instead"

    _CAMEL_CASE_ATTRIBUTE_ERROR = "Attribute '%(attributeName)s' uses camelCase. Use either '.%(propertyName)s=\"${...}\"' or '%(dashCaseName)s' instead"

    _INVALID_BOOLEAN_ATTRIBUTE_EXPRESSION_ERROR = "Invalid boolean attribute expression: '?%(attributeName)s=' syntax only works with '${...}' rvalues. Use just '%(dashCaseName)s' if always `true` or '?%(dashCaseName)s=\"${...}\"' for a dynamic binding"

    _NO_STATIC_TRUE_BOOLEAN_ERROR = "Boolean attribute '%(attributeName)s' does not need to be set to '=\"true\"'. Use either '%(dashCaseName)s' or '.%(propertyName)s=\"${true}\"' instead"

    _INVALID_PROPERTY_EXPRESSION_ERROR = "Invalid property expression: '.%(propertyName)s=' only works with '${...}' rvalues. Use attribute expression '%(dashCaseName)s=\"...\"' for a static value, or '.%(propertyName)s=\"${...}\"' for a dynamic binding"

    _BOOLEAN_PROPERTY_ATTRIBUTE_BINDING_ERROR = "Boolean property '%(propertyName)s' on element '%(tagName)s' can't be bound using a plain Lit attribute expression '%(attributeName)s=\"${...}\"'. Use either boolean attribute expression '?%(attributeName)s=\"${...}\"' or property expression '.%(propertyName)s=\"${...}\"' instead"

    _PROPERTY_TYPE_MISMATCH_ERROR = "Property type mismatch: '%(propertyName)s' is declared as '%(declaredType)s' reactive property but is typed as '%(tsType)s'"

    _BINDING_TYPE_MISMATCH_ERROR = "Type mismatch in property binding: Property '%(propertyName)s' on element '%(tagName)s' expects type '%(expectedType)s', but was provided '%(providedType)s'"

    _ATTRIBUTE_BINDING_TYPE_MISMATCH_ERROR = "Type mismatch in attribute binding: Property '%(propertyName)s' on element '%(tagName)s' expects type '%(expectedType)s', but was provided '%(providedType)s'"

    _PROPERTY_NOT_FOUND_ERROR = (
      "Property '%(propertyName)s' was not found on element '%(tagName)s'"
    )

    _BINDING_TYPE_MISMATCH_PREFIX_ERROR = "Type mismatch in property binding: Property '%(propertyName)s' on element '%(tagName)s'"

    _LISTENER_NOT_CALLABLE_ERROR = (
      "Event listener for '@%(eventName)s' must be callable"
    )

    _NON_PUBLIC_PROPERTY_BINDING_ERROR = "Cannot bind to '%(visibility)s' property '%(propertyName)s' on element '%(tagName)s'. Make it public instead"

    # The following strings *should* appear in the error output.
    errors = [
      _LISTENER_NOT_CALLABLE_ERROR
      % {
        'eventName': 'click',
      },
      _BINDING_TYPE_MISMATCH_ERROR
      % {
        'propertyName': 'fooString',
        'tagName': 'hello-world-child',
        'expectedType': 'string',
        'providedType': 'number[]',
      },
      _BINDING_TYPE_MISMATCH_ERROR
      % {
        'propertyName': 'fooNumber',
        'tagName': 'hello-world-child',
        'expectedType': 'number',
        'providedType': 'string',
      },
      _BINDING_TYPE_MISMATCH_ERROR
      % {
        'propertyName': 'fooArray',
        'tagName': 'hello-world-child',
        'expectedType': 'number[]',
        'providedType': 'string',
      },
      _BINDING_TYPE_MISMATCH_ERROR
      % {
        'propertyName': 'fooBoolean',
        'tagName': 'hello-world-child',
        'expectedType': 'boolean',
        'providedType': 'string[]',
      },
      _BINDING_TYPE_MISMATCH_ERROR
      % {
        'propertyName': 'fooObject',
        'tagName': 'hello-world-child',
        'expectedType': '{ bar: string; }',
        'providedType': '"A" | "B"',
      },
      _INCORRECT_ATTRIBUTE_ERROR
      % {
        'attributeName': 'value',
        'propertyName': 'value',
        'propertyExpression': '.value=',
      },
      _INCORRECT_ATTRIBUTE_ERROR
      % {
        'attributeName': 'aria-description',
        'propertyName': 'description',
        'propertyExpression': '.ariaDescription=',
      },
      _INCORRECT_BOOLEAN_ERROR
      % {
        'attributeName': 'invalid',
        'propertyName': 'errorMessage',
      },
      _INCORRECT_BOOLEAN_ERROR
      % {
        'attributeName': 'disabled',
        'propertyName': 'buttonDisabled',
      },
      _NO_TRUE_BINDING_ERROR
      % {
        'attributeName': 'readonly',
        'propertyName': 'readonly',
      },
      _NO_FALSE_BINDING_ERROR
      % {
        'attributeName': 'hidden',
        'propertyName': 'hidden',
      },
      _NO_FALSE_BINDING_ERROR
      % {
        'attributeName': 'some-multi-word-attr',
        'propertyName': 'someMultiWordAttr',
      },
      _INCORRECT_BOOLEAN_ERROR
      % {
        'attributeName': 'hidden',
        'propertyName': 'this.getErrorMessage()',
      },
      _INCORRECT_ATTRIBUTE_ERROR
      % {
        'attributeName': 'aria-label',
        'propertyName': 'this.getLabels()',
        'propertyExpression': '.ariaLabel=',
      },
      _PROPERTY_NOT_FOUND_ERROR
      % {
        'propertyName': 'nonExistentProperty',
        'tagName': 'hello-world-child',
      },
      _BINDING_TYPE_MISMATCH_ERROR
      % {
        'propertyName': 'mixinString',
        'tagName': 'hello-world-child',
        'expectedType': 'string',
        'providedType': 'boolean',
      },
      _BINDING_TYPE_MISMATCH_ERROR
      % {
        'propertyName': 'mixinString',
        'tagName': 'hello-world-child',
        'expectedType': 'string',
        'providedType': 'boolean',
      },
      _CAMEL_CASE_ATTRIBUTE_ERROR
      % {
        'attributeName': '?fooBoolean',
        'propertyName': 'fooBoolean',
        'dashCaseName': '?foo-boolean',
      },
      _CAMEL_CASE_ATTRIBUTE_ERROR
      % {
        'attributeName': 'fooNumber',
        'propertyName': 'fooNumber',
        'dashCaseName': 'foo-number',
      },
      _CAMEL_CASE_ATTRIBUTE_ERROR
      % {
        'attributeName': 'fooString',
        'propertyName': 'fooString',
        'dashCaseName': 'foo-string',
      },
      _INVALID_BOOLEAN_ATTRIBUTE_EXPRESSION_ERROR
      % {
        'attributeName': 'is-collapsible',
        'dashCaseName': 'is-collapsible',
      },
      _INVALID_BOOLEAN_ATTRIBUTE_EXPRESSION_ERROR
      % {
        'attributeName': 'foo-boolean',
        'dashCaseName': 'foo-boolean',
      },
      _NO_STATIC_TRUE_BOOLEAN_ERROR
      % {
        'attributeName': 'foo-boolean',
        'dashCaseName': 'foo-boolean',
        'propertyName': 'fooBoolean',
      },
      _NO_STATIC_TRUE_BOOLEAN_ERROR
      % {
        'attributeName': 'disabled',
        'dashCaseName': 'disabled',
        'propertyName': 'disabled',
      },
      _INVALID_PROPERTY_EXPRESSION_ERROR
      % {
        'propertyName': 'fooString',
        'dashCaseName': 'foo-string',
      },
      _BINDING_TYPE_MISMATCH_ERROR
      % {
        'propertyName': 'fooBoolean',
        'tagName': 'hello-world-child',
        'expectedType': 'boolean',
        'providedType': 'string',
      },
      _BOOLEAN_PROPERTY_ATTRIBUTE_BINDING_ERROR
      % {
        'propertyName': 'fooBoolean',
        'tagName': 'hello-world-child',
        'attributeName': 'foo-boolean',
      },
      _BOOLEAN_PROPERTY_ATTRIBUTE_BINDING_ERROR
      % {
        'propertyName': 'readOnly',
        'tagName': 'input',
        'attributeName': 'readonly',
      },
      _ATTRIBUTE_BINDING_TYPE_MISMATCH_ERROR
      % {
        'propertyName': 'fooNumber',
        'tagName': 'hello-world-child',
        'expectedType': 'number',
        'providedType': 'boolean',
      },
      _INCORRECT_ATTRIBUTE_ERROR
      % {
        'attributeName': 'foo-array',
        'propertyName': 'fooArray',
        'propertyExpression': '.fooArray=',
      },
      _INCORRECT_ATTRIBUTE_ERROR
      % {
        'attributeName': 'foo-object',
        'propertyName': 'fooObject',
        'propertyExpression': '.fooObject=',
      },
      _PROPERTY_NOT_FOUND_ERROR
      % {
        'propertyName': 'afterStaticGt',
        'tagName': 'hello-world-child',
      },
      _PROPERTY_NOT_FOUND_ERROR
      % {
        'propertyName': 'afterDynamicGt',
        'tagName': 'hello-world-child',
      },
      _NON_PUBLIC_PROPERTY_BINDING_ERROR
      % {
        'visibility': 'protected',
        'propertyName': 'protectedProp',
        'tagName': 'hello-world-child',
      },
      _NON_PUBLIC_PROPERTY_BINDING_ERROR
      % {
        'visibility': 'protected',
        'propertyName': 'protectedAttr',
        'tagName': 'hello-world-child',
      },
      _NON_PUBLIC_PROPERTY_BINDING_ERROR
      % {
        'visibility': 'protected',
        'propertyName': 'protectedBool',
        'tagName': 'hello-world-child',
      },
      _NON_PUBLIC_PROPERTY_BINDING_ERROR
      % {
        'visibility': 'private',
        'propertyName': 'privateProp_',
        'tagName': 'hello-world-child',
      },
      _NON_PUBLIC_PROPERTY_BINDING_ERROR
      % {
        'visibility': 'private',
        'propertyName': 'privateAttr_',
        'tagName': 'hello-world-child',
      },
      _NON_PUBLIC_PROPERTY_BINDING_ERROR
      % {
        'visibility': 'private',
        'propertyName': 'privateBool_',
        'tagName': 'hello-world-child',
      },
    ]
    for e in errors:
      self.assertTrue(
        e in str(context.exception), f'Didn\'t find expected error: {e}'
      )

    # The following strings *should not* appear in the error output.
    non_errors = [
      _INCORRECT_ATTRIBUTE_ERROR
      % {
        'attributeName': 'aria-label',
        'propertyName': 'label',
        'propertyExpression': '.ariaLabel=',
      },
      _INCORRECT_ATTRIBUTE_ERROR
      % {
        'attributeName': 'error-message',
        'propertyName': 'errorMessage',
        'propertyExpression': '.errorMessage=',
      },
      _INCORRECT_BOOLEAN_ERROR
      % {
        'attributeName': 'disabled',
        'propertyName': 'disabled',
      },
      _INCORRECT_ATTRIBUTE_ERROR
      % {
        'attributeName': 'min',
        'propertyName': 'limits',
        'propertyExpression': '.min=',
      },
      _INCORRECT_ATTRIBUTE_ERROR
      % {
        'attributeName': 'max',
        'propertyName': 'limits',
        'propertyExpression': '.max=',
      },
      _BINDING_TYPE_MISMATCH_PREFIX_ERROR
      % {
        'propertyName': 'innerHTML',
        'tagName': 'div',
      },
      _BINDING_TYPE_MISMATCH_PREFIX_ERROR
      % {
        'propertyName': 'style',
        'tagName': 'div',
      },
      _PROPERTY_NOT_FOUND_ERROR
      % {
        'propertyName': 'mixinString',
        'tagName': 'hello-world-child',
      },
      _INVALID_BOOLEAN_ATTRIBUTE_EXPRESSION_ERROR
      % {
        'attributeName': 'disabled',
        'dashCaseName': 'disabled',
      },
      _NO_STATIC_TRUE_BOOLEAN_ERROR
      % {
        'attributeName': 'aria-hidden',
        'dashCaseName': 'aria-hidden',
        'propertyName': 'ariaHidden',
      },
      _NO_STATIC_TRUE_BOOLEAN_ERROR
      % {
        'attributeName': 'draggable',
        'dashCaseName': 'draggable',
        'propertyName': 'draggable',
      },
      _NO_STATIC_TRUE_BOOLEAN_ERROR
      % {
        'attributeName': 'foo-string',
        'dashCaseName': 'foo-string',
        'propertyName': 'fooString',
      },
      _CAMEL_CASE_ATTRIBUTE_ERROR
      % {
        'attributeName': 'viewBox',
        'propertyName': 'viewBox',
        'dashCaseName': 'view-box',
      },
      _BINDING_TYPE_MISMATCH_ERROR
      % {
        'propertyName': 'fooString',
        'tagName': 'hello-world-child',
        'expectedType': 'string',
        'providedType': 'string',
      },
      _ATTRIBUTE_BINDING_TYPE_MISMATCH_ERROR
      % {
        'propertyName': 'fooNumber',
        'tagName': 'hello-world-child',
        'expectedType': 'number',
        'providedType': 'number',
      },
      _ATTRIBUTE_BINDING_TYPE_MISMATCH_ERROR
      % {
        'propertyName': 'fooString',
        'tagName': 'hello-world-child',
        'expectedType': 'string',
        'providedType': 'number',
      },
      _ATTRIBUTE_BINDING_TYPE_MISMATCH_ERROR
      % {
        'propertyName': 'tabIndex',
        'tagName': 'input',
        'expectedType': 'number',
        'providedType': 'string',
      },
      _INVALID_BOOLEAN_ATTRIBUTE_EXPRESSION_ERROR
      % {
        'attributeName': 'private-bool',
        'dashCaseName': 'private-bool',
      },
      _INVALID_BOOLEAN_ATTRIBUTE_EXPRESSION_ERROR
      % {
        'attributeName': 'private-bool_',
        'dashCaseName': 'private-bool_',
      },
      _INCORRECT_ATTRIBUTE_ERROR
      % {
        'attributeName': 'part',
        'propertyName': 'part',
        'propertyExpression': '.part=',
      },
      _INCORRECT_ATTRIBUTE_ERROR
      % {
        'attributeName': 'sandbox',
        'propertyName': 'sandbox',
        'propertyExpression': '.sandbox=',
      },
      _INCORRECT_ATTRIBUTE_ERROR
      % {
        'attributeName': 'foo',
        'propertyName': 'limits',
        'propertyExpression': '.foo=',
      },
      _INCORRECT_ATTRIBUTE_ERROR
      % {
        'attributeName': 'bar',
        'propertyName': 'limits',
        'propertyExpression': '.bar=',
      },
      _INCORRECT_ATTRIBUTE_ERROR
      % {
        'attributeName': 'private-attr_',
        'propertyName': 'this.getLabels()',
        'propertyExpression': '.privateAttr_=',
      },
      _NO_FALSE_BINDING_ERROR
      % {
        'attributeName': 'private-bool_',
        'propertyName': 'privateBool_',
      },
    ]
    for e in non_errors:
      self.assertFalse(
        e in str(context.exception), f'Found unexpected error: {e}'
      )

  def testWebUiEslintPlugin_LitElementBindings_TemplatizedDomNodes(self):
    with self.assertRaises(RuntimeError) as context:
      self._run_test(
        [
          "with_webui_plugin_lit_element_bindings_templatized_dom_nodes_violations.ts",
          "with_webui_plugin_lit_element_bindings_templatized_dom_nodes_violations.html.ts",
          "with_webui_plugin_lit_element_bindings_templatized_dom_nodes_child.ts",
        ]
      )

    _EXPECTED_STRING = "@webui-eslint/lit-element-expressions"
    self.assertTrue(_EXPECTED_STRING in str(context.exception))

    _BINDING_TYPE_MISMATCH_ERROR = "Type mismatch in property binding: Property '%(propertyName)s' on element '%(tagName)s' expects type '%(expectedType)s', but was provided '%(providedType)s'"

    errors = [
      _BINDING_TYPE_MISMATCH_ERROR
      % {
        'propertyName': 'items',
        'tagName': 'generic-list',
        'expectedType': 'string[]',
        'providedType': 'number[]',
      },
      _BINDING_TYPE_MISMATCH_ERROR
      % {
        'propertyName': 'selectedItem',
        'tagName': 'generic-list',
        'expectedType': 'string | undefined',
        'providedType': 'number',
      },
    ]
    for e in errors:
      self.assertTrue(
        e in str(context.exception), f'Didn\'t find expected error: {e}'
      )

    non_errors = [
      _BINDING_TYPE_MISMATCH_ERROR
      % {
        'propertyName': 'items',
        'tagName': 'generic-list',
        'expectedType': 'number[]',
        'providedType': 'string[]',
      },
      _BINDING_TYPE_MISMATCH_ERROR
      % {
        'propertyName': 'selectedItem',
        'tagName': 'generic-list',
        'expectedType': 'number | undefined',
        'providedType': 'string',
      },
    ]
    for e in non_errors:
      self.assertFalse(
        e in str(context.exception), f'Found unexpected error: {e}'
      )

  def testWebUiEslintPlugin_NoMixedTypeAndValueImports(self):
    with self.assertRaises(RuntimeError) as context:
      self._run_test(
        ["with_webui_plugin_no_mixed_type_and_value_imports_violations.ts"]
      )

    _EXPECTED_STRING = "@webui-eslint/no-mixed-type-and-value-imports"
    self.assertTrue(_EXPECTED_STRING in str(context.exception))

    _EXPECTED_ERROR = "Do not mix type and value imports in the same statement. Split them into separate import statements instead"
    self.assertTrue(_EXPECTED_ERROR in str(context.exception))

  def testWebUiEslintPlugin_NoReExports(self):
    with self.assertRaises(RuntimeError) as context:
      self._run_test(["with_webui_plugin_no_re_exports_violations.ts"])

    _EXPECTED_STRING = "@webui-eslint/no-re-exports"
    self.assertTrue(_EXPECTED_STRING in str(context.exception))

    _EXPECTED_ERROR = (
      "Re-exporting '%(exportName)s' is not allowed, except in top-level "
      "barrel files (files with only import/export statements). Import "
      "directly from the original source file instead"
    )

    errors = [
      _EXPECTED_ERROR % {'exportName': 'nothing'},
      _EXPECTED_ERROR % {'exportName': 'PropertyValues'},
      _EXPECTED_ERROR % {'exportName': 'css'},
      _EXPECTED_ERROR % {'exportName': 'CSSResultGroup'},
    ]
    for e in errors:
      self.assertTrue(
        e in str(context.exception), f"Didn't find expected error: {e}"
      )

    non_errors = [
      _EXPECTED_ERROR % {'exportName': 'localConst'},
      _EXPECTED_ERROR % {'exportName': 'LocalInterface'},
    ]
    for e in non_errors:
      self.assertFalse(
        e in str(context.exception), f'Found unexpected error: {e}'
      )

  def testWebUiEslintPlugin_NoAssertEqualsBoolean(self):
    with self.assertRaises(RuntimeError) as context:
      self._run_test(
        ["with_webui_plugin_no_assert_equals_boolean_violations.ts"]
      )

    _EXPECTED_STRING = "@webui-eslint/no-assert-equals-boolean"
    self.assertTrue(_EXPECTED_STRING in str(context.exception))

    errors = [
      "Use assertTrue(bool) instead of assertEquals(true, bool)",
      "Use assertTrue(bool) instead of assertEquals(bool, true)",
      "Use assertFalse(bool) instead of assertEquals(false, bool)",
      "Use assertFalse(bool) instead of assertEquals(bool, false)",
    ]
    for e in errors:
      self.assertTrue(e in str(context.exception))

    non_errors = [
      "Use assertTrue(notBool) instead of assertEquals(true, notBool)",
      "Use assertTrue(notBool) instead of assertEquals(notBool, true)",
      "Use assertFalse(notBool) instead of assertEquals(false, notBool)",
      "Use assertFalse(notBool) instead of assertEquals(notBool, false)",
      "Use assertTrue(anyBool) instead of assertEquals(true, anyBool)",
      "Use assertTrue(anyBool) instead of assertEquals(anyBool, true)",
      "Use assertFalse(anyBool) instead of assertEquals(false, anyBool)",
      "Use assertFalse(anyBool) instead of assertEquals(anyBool, false)",
    ]
    for e in non_errors:
      self.assertFalse(
        e in str(context.exception), f'Found unexpected error: {e}'
      )

  def testWebUiEslintPlugin_LitUseFireHelper(self):
    with self.assertRaises(RuntimeError) as context:
      self._run_test(["with_webui_plugin_lit_use_fire_helper_violations.ts"])

    _EXPECTED_STRING = "@webui-eslint/lit-use-fire-helper"
    self.assertTrue(_EXPECTED_STRING in str(context.exception))

    _EXPECTED_USE_FIRE_HELPER_ERROR = "Use %(expr)s.fire(...) instead of %(expr)s.dispatchEvent(new CustomEvent(...))"
    _EXPECTED_USE_FIRE_HELPER_WITH_EVENT_NAME_ERROR = "Use %(expr)s.fire(...) instead of %(expr)s.dispatchEvent(new CustomEvent(...)), for event '%(eventName)s'"

    errors = [
      _EXPECTED_USE_FIRE_HELPER_WITH_EVENT_NAME_ERROR
      % {
        'expr': 'this',
        'eventName': 'this1-updated',
      },
      _EXPECTED_USE_FIRE_HELPER_WITH_EVENT_NAME_ERROR
      % {
        'expr': 'this',
        'eventName': 'this2-updated',
      },
      _EXPECTED_USE_FIRE_HELPER_ERROR
      % {
        'expr': 'this',
      },
      _EXPECTED_USE_FIRE_HELPER_WITH_EVENT_NAME_ERROR
      % {
        'expr': 'childElement',
        'eventName': 'foo1-updated',
      },
      _EXPECTED_USE_FIRE_HELPER_WITH_EVENT_NAME_ERROR
      % {
        'expr': 'parentElement',
        'eventName': 'foo2-updated',
      },
      _EXPECTED_USE_FIRE_HELPER_ERROR
      % {
        'expr': 'parentElement',
      },
      _EXPECTED_USE_FIRE_HELPER_WITH_EVENT_NAME_ERROR
      % {
        'expr': 'queriedChild!',
        'eventName': 'foo4-updated',
      },
    ]
    for e in errors:
      self.assertTrue(
        e in str(context.exception), f'Didn\'t find expected error: {e}'
      )

    non_errors = [
      _EXPECTED_USE_FIRE_HELPER_WITH_EVENT_NAME_ERROR
      % {
        'expr': 'this',
        'eventName': 'this-bar-updated',
      },
      _EXPECTED_USE_FIRE_HELPER_WITH_EVENT_NAME_ERROR
      % {
        'expr': 'this',
        'eventName': 'non-lit-this-updated',
      },
      _EXPECTED_USE_FIRE_HELPER_WITH_EVENT_NAME_ERROR
      % {
        'expr': 'htmlElement',
        'eventName': 'bar1-updated',
      },
      _EXPECTED_USE_FIRE_HELPER_WITH_EVENT_NAME_ERROR
      % {
        'expr': 'window',
        'eventName': 'bar2-updated',
      },
      _EXPECTED_USE_FIRE_HELPER_WITH_EVENT_NAME_ERROR
      % {
        'expr': 'anyElement',
        'eventName': 'bar3-updated',
      },
      _EXPECTED_USE_FIRE_HELPER_WITH_EVENT_NAME_ERROR
      % {
        'expr': 'childElement',
        'eventName': 'bar4-updated',
      },
      _EXPECTED_USE_FIRE_HELPER_WITH_EVENT_NAME_ERROR
      % {
        'expr': 'childElement',
        'eventName': 'bar5-updated',
      },
      _EXPECTED_USE_FIRE_HELPER_WITH_EVENT_NAME_ERROR
      % {
        'expr': 'childElement',
        'eventName': 'bar6-updated',
      },
    ]
    for e in non_errors:
      self.assertFalse(
        e in str(context.exception), f'Found unexpected error: {e}'
      )

  def testWebUiEslintPlugin_LitUseDollarSign(self):
    with self.assertRaises(RuntimeError) as context:
      self._run_test(["with_webui_plugin_lit_use_dollar_sign_violations.ts"])

    _EXPECTED_STRING = "@webui-eslint/lit-use-dollar-sign"
    self.assertTrue(_EXPECTED_STRING in str(context.exception))

    _EXPECTED_ERROR = "Use %(elementExpr)s.$.%(id)s instead of %(queryExpr)s"

    errors = [
      _EXPECTED_ERROR
      % {
        'elementExpr': 'this',
        'id': 'myButton',
        'queryExpr': "this.shadowRoot.querySelector('#myButton')",
      },
      _EXPECTED_ERROR
      % {
        'elementExpr': 'this',
        'id': 'myButton',
        'queryExpr': "this.shadowRoot?.querySelector('#myButton')",
      },
      _EXPECTED_ERROR
      % {
        'elementExpr': 'childElement',
        'id': 'myButton',
        'queryExpr': "childElement.shadowRoot.querySelector('#myButton')",
      },
      _EXPECTED_ERROR
      % {
        'elementExpr': 'childElement',
        'id': 'myButton',
        'queryExpr': "childElement.shadowRoot?.querySelector<HTMLElement>('#myButton')",
      },
    ]
    for e in errors:
      self.assertTrue(
        e in str(context.exception), f"Didn't find expected error: {e}"
      )

    non_errors = [
      _EXPECTED_ERROR
      % {
        'elementExpr': 'this',
        'id': 'unknownButton',
        'queryExpr': "this.shadowRoot.querySelector('#unknownButton')",
      },
      _EXPECTED_ERROR
      % {
        'elementExpr': 'childElement',
        'id': 'unknownButton',
        'queryExpr': "childElement.shadowRoot.querySelector('#unknownButton')",
      },
      _EXPECTED_ERROR
      % {
        'elementExpr': 'childElement',
        'id': 'myButton',
        'queryExpr': "childElement.querySelector('#myButton')",
      },
      _EXPECTED_ERROR
      % {
        'elementExpr': 'nonLitElement',
        'id': 'myButton',
        'queryExpr': "nonLitElement.shadowRoot!.querySelector('#myButton')",
      },
      _EXPECTED_ERROR
      % {
        'elementExpr': 'anyElement',
        'id': 'myButton',
        'queryExpr': "anyElement.shadowRoot.querySelector('#myButton')",
      },
    ]
    for e in non_errors:
      self.assertFalse(
        e in str(context.exception), f'Found unexpected error: {e}'
      )

  def testWebUiEslintPlugin_LitMemberVisibility(self):
    with self.assertRaises(RuntimeError) as context:
      self._run_test(
        [
          "with_webui_plugin_lit_member_visibility_violations.ts",
          "with_webui_plugin_lit_member_visibility_violations.html.ts",
          "with_webui_plugin_lit_member_visibility_violations_repo_sub.html.ts",
          "with_webui_plugin_lit_member_visibility_violations_sub.html.ts",
          "with_webui_plugin_lit_member_visibility_violations_no_template_file.ts",
        ]
      )

    _EXPECTED_STRING = "@webui-eslint/lit-member-visibility"
    self.assertTrue(_EXPECTED_STRING in str(context.exception))
    self.assertNotIn(
      "@webui-eslint/lit-reactive-properties", str(context.exception)
    )
    self.assertNotIn(
      "@webui-eslint/lit-property-accessor", str(context.exception)
    )

    _UNNECESSARY_PROTECTED_PROPERTY_ERROR = "Property '%(propertyName)s' in class '%(className)s' is marked 'protected' but is not referenced in the HTML template. Mark it as 'private' instead"
    _UNNECESSARY_PROTECTED_METHOD_ERROR = "%(methodType)s '%(methodName)s' in class '%(className)s' is marked 'protected' but is not referenced in the HTML template. Mark it as 'private' instead"

    class_name = 'WithWebuiPluginLitMemberVisibilityViolationsElement'
    inline_class_name = 'InlineTemplateDummyTestElement'
    no_template_class_name = 'NoTemplateDummyTestElement'
    extended_parent_class_name = 'ExtendedConcreteParentElement'
    extended_child_class_name = 'ExtendedConcreteChildElement'

    errors = [
      _UNNECESSARY_PROTECTED_PROPERTY_ERROR
      % {
        'propertyName': 'unusedProtectedAccessor_',
        'className': class_name,
      },
      _UNNECESSARY_PROTECTED_PROPERTY_ERROR
      % {
        'propertyName': 'unusedProtectedProp_',
        'className': class_name,
      },
      _UNNECESSARY_PROTECTED_METHOD_ERROR
      % {
        'methodType': 'Method',
        'methodName': 'unusedProtectedMethod_',
        'className': class_name,
      },
      _UNNECESSARY_PROTECTED_METHOD_ERROR
      % {
        'methodType': 'Getter',
        'methodName': 'unusedProtectedGetter_',
        'className': class_name,
      },
      _UNNECESSARY_PROTECTED_METHOD_ERROR
      % {
        'methodType': 'Setter',
        'methodName': 'unusedProtectedSetter_',
        'className': class_name,
      },
      _UNNECESSARY_PROTECTED_PROPERTY_ERROR
      % {
        'propertyName': 'unusedProtectedInlineAccessor_',
        'className': inline_class_name,
      },
      _UNNECESSARY_PROTECTED_METHOD_ERROR
      % {
        'methodType': 'Method',
        'methodName': 'unusedProtectedInlineMethod_',
        'className': inline_class_name,
      },
      _UNNECESSARY_PROTECTED_PROPERTY_ERROR
      % {
        'propertyName': 'unusedProtectedNoTemplateProp_',
        'className': no_template_class_name,
      },
      _UNNECESSARY_PROTECTED_METHOD_ERROR
      % {
        'methodType': 'Method',
        'methodName': 'unusedProtectedNoTemplateMethod_',
        'className': no_template_class_name,
      },
      _UNNECESSARY_PROTECTED_METHOD_ERROR
      % {
        'methodType': 'Method',
        'methodName': 'unusedChildProtectedMethod_',
        'className': extended_child_class_name,
      },
    ]
    for e in errors:
      self.assertTrue(
        e in str(context.exception), f"Didn't find expected error: {e}"
      )

    non_errors = [
      _UNNECESSARY_PROTECTED_PROPERTY_ERROR
      % {
        'propertyName': 'usedProtectedAccessor_',
        'className': class_name,
      },
      _UNNECESSARY_PROTECTED_PROPERTY_ERROR
      % {
        'propertyName': 'usedInSubTemplateAccessor_',
        'className': class_name,
      },
      _UNNECESSARY_PROTECTED_PROPERTY_ERROR
      % {
        'propertyName': 'usedInRepoSubTemplateAccessor_',
        'className': class_name,
      },
      _UNNECESSARY_PROTECTED_PROPERTY_ERROR
      % {
        'propertyName': 'usedProtectedProp_',
        'className': class_name,
      },
      _UNNECESSARY_PROTECTED_PROPERTY_ERROR
      % {
        'propertyName': 'usedInNestedExpr_',
        'className': class_name,
      },
      _UNNECESSARY_PROTECTED_PROPERTY_ERROR
      % {
        'propertyName': 'reflectedProtectedAccessor_',
        'className': class_name,
      },
      _UNNECESSARY_PROTECTED_PROPERTY_ERROR
      % {
        'propertyName': 'privateAccessor_',
        'className': class_name,
      },
      _UNNECESSARY_PROTECTED_PROPERTY_ERROR
      % {
        'propertyName': 'publicAccessor',
        'className': class_name,
      },
      _UNNECESSARY_PROTECTED_PROPERTY_ERROR
      % {
        'propertyName': 'baseProtectedProp_',
        'className': class_name,
      },
      _UNNECESSARY_PROTECTED_PROPERTY_ERROR
      % {
        'propertyName': 'unusedBaseProp_',
        'className': 'BaseDummyElement',
      },
      _UNNECESSARY_PROTECTED_PROPERTY_ERROR
      % {
        'propertyName': 'mixinProp_',
        'className': 'DummyMixin',
      },
      _UNNECESSARY_PROTECTED_PROPERTY_ERROR
      % {
        'propertyName': 'usedProtectedInlineAccessor_',
        'className': inline_class_name,
      },
      _UNNECESSARY_PROTECTED_METHOD_ERROR
      % {
        'methodType': 'Method',
        'methodName': 'constructor',
        'className': class_name,
      },
      _UNNECESSARY_PROTECTED_METHOD_ERROR
      % {
        'methodType': 'Method',
        'methodName': 'baseProtectedMethod_',
        'className': class_name,
      },
      _UNNECESSARY_PROTECTED_METHOD_ERROR
      % {
        'methodType': 'Method',
        'methodName': 'baseAbstractMethod_',
        'className': class_name,
      },
      _UNNECESSARY_PROTECTED_METHOD_ERROR
      % {
        'methodType': 'Method',
        'methodName': 'onButtonClick_',
        'className': class_name,
      },
      _UNNECESSARY_PROTECTED_METHOD_ERROR
      % {
        'methodType': 'Method',
        'methodName': 'usedProtectedMethod_',
        'className': class_name,
      },
      _UNNECESSARY_PROTECTED_METHOD_ERROR
      % {
        'methodType': 'Method',
        'methodName': 'usedInSubTemplateMethod_',
        'className': class_name,
      },
      _UNNECESSARY_PROTECTED_METHOD_ERROR
      % {
        'methodType': 'Method',
        'methodName': 'usedInRepoSubTemplateMethod_',
        'className': class_name,
      },
      _UNNECESSARY_PROTECTED_METHOD_ERROR
      % {
        'methodType': 'Getter',
        'methodName': 'usedProtectedInlineGetter_',
        'className': inline_class_name,
      },
      _UNNECESSARY_PROTECTED_METHOD_ERROR
      % {
        'methodType': 'Method',
        'methodName': 'privateMethod_',
        'className': class_name,
      },
      _UNNECESSARY_PROTECTED_METHOD_ERROR
      % {
        'methodType': 'Method',
        'methodName': 'mixinMethod_',
        'className': 'DummyMixin',
      },
      _UNNECESSARY_PROTECTED_METHOD_ERROR
      % {
        'methodType': 'Method',
        'methodName': 'usedProtectedInlineMethod_',
        'className': inline_class_name,
      },
      _UNNECESSARY_PROTECTED_PROPERTY_ERROR
      % {
        'propertyName': 'parentProtectedProp_',
        'className': extended_parent_class_name,
      },
      _UNNECESSARY_PROTECTED_METHOD_ERROR
      % {
        'methodType': 'Method',
        'methodName': 'parentProtectedMethod_',
        'className': extended_parent_class_name,
      },
      _UNNECESSARY_PROTECTED_METHOD_ERROR
      % {
        'methodType': 'Method',
        'methodName': 'exprParentMethod_',
        'className': 'ExtendedViaExprParentElement',
      },
    ]
    for e in non_errors:
      self.assertFalse(
        e in str(context.exception), f'Found unexpected error: {e}'
      )

  def testWebUiEslintPlugin_UseAssertNotReachedCase(self):
    with self.assertRaises(RuntimeError) as context:
      self._run_test(
        ["with_webui_plugin_use_assert_not_reached_case_violations.ts"]
      )

    _EXPECTED_STRING = "@webui-eslint/use-assert-not-reached-case"
    self.assertTrue(_EXPECTED_STRING in str(context.exception))

    _EXPECTED_ERROR = (
      "Switch statements on enum types must call "
      "assertNotReachedCase(%(discriminant)s) in the 'default' clause"
    )

    errors = [
      _EXPECTED_ERROR % {'discriminant': 'valAssertNotReached'},
      _EXPECTED_ERROR % {'discriminant': 'valFallbackReturn'},
      _EXPECTED_ERROR % {'discriminant': 'valFallbackBreak'},
      _EXPECTED_ERROR % {'discriminant': 'valEmptyDefault'},
      _EXPECTED_ERROR % {'discriminant': 'valBlockDefault'},
      _EXPECTED_ERROR % {'discriminant': 'valMojom'},
      _EXPECTED_ERROR % {'discriminant': 'valNullable'},
      _EXPECTED_ERROR % {'discriminant': 'valAsNever'},
      _EXPECTED_ERROR % {'discriminant': 'this.accessorProp'},
      _EXPECTED_ERROR % {'discriminant': 'this.holder!.propEnum'},
      _EXPECTED_ERROR % {'discriminant': 'this.getterProp'},
    ]
    for e in errors:
      self.assertTrue(
        e in str(context.exception), f"Didn't find expected error: {e}"
      )

    non_errors = [
      _EXPECTED_ERROR % {'discriminant': 'valValidDirect'},
      _EXPECTED_ERROR % {'discriminant': 'valValidMsg'},
      _EXPECTED_ERROR % {'discriminant': 'valValidReturn'},
      _EXPECTED_ERROR % {'discriminant': 'valValidBlock'},
      _EXPECTED_ERROR % {'discriminant': 'valValidNullable'},
      _EXPECTED_ERROR % {'discriminant': 'valUnion.kind'},
      _EXPECTED_ERROR % {'discriminant': 'valNoDefault'},
      _EXPECTED_ERROR % {'discriminant': 'valString'},
      _EXPECTED_ERROR % {'discriminant': 'valNumber'},
      _EXPECTED_ERROR % {'discriminant': 'valStrUnion'},
      _EXPECTED_ERROR % {'discriminant': 'valSubset'},
      _EXPECTED_ERROR % {'discriminant': 'valTwoEnums'},
      _EXPECTED_ERROR % {'discriminant': 'valWidenedNum'},
      _EXPECTED_ERROR % {'discriminant': 'valWidenedStr'},
      _EXPECTED_ERROR % {'discriminant': 'valEmpty'},
      _EXPECTED_ERROR % {'discriminant': 'valAny'},
      _EXPECTED_ERROR % {'discriminant': 'valUnknown'},
      _EXPECTED_ERROR % {'discriminant': 'getNumEnum()'},
      _EXPECTED_ERROR % {'discriminant': 'valOptHolder?.propEnum'},
      _EXPECTED_ERROR % {'discriminant': 'valNonNullArg!'},
      _EXPECTED_ERROR % {'discriminant': 'this.validGetterProp'},
    ]
    for e in non_errors:
      self.assertFalse(
        e in str(context.exception), f'Found unexpected error: {e}'
      )

  def testWebUiEslintPlugin_NoUnsafeI18nHtml(self):
    with self.assertRaises(RuntimeError) as context:
      self._run_test(
        ["with_webui_plugin_no_unsafe_i18n_html_violations.html.ts"]
      )

    _EXPECTED_STRING = "@webui-eslint/no-unsafe-i18n-html"
    self.assertTrue(_EXPECTED_STRING in str(context.exception))

    _UNQUOTED_I18N_PLACEHOLDER_ERROR = (
      "Unquoted i18n placeholder '%(placeholder)s' inside <%(tagName)s> tag."
      ' Wrap attribute values in double quotes (e.g.'
      ' attr="%(placeholder)s")'
    )

    _UNSAFE_I18N_PLACEHOLDER_ERROR = (
      "Unsafe i18n placeholder '%(placeholder)s' in %(context)s."
      ' Use a Lit binding or static markup instead'
    )

    _MISSING_I18N_HTML_IMPORT_ERROR = (
      'Found $i18n{} placeholder in a Lit template without '
      '<!--_html_template_start_--> / <!--_html_template_end_--> markers. '
      "Import `html` from '//resources/cr_elements/i18n_html.js' instead"
    )

    _MISSING_MARKERS_I18N_RAW_ERROR = (
      'Found $i18nRaw{} placeholder in a Lit template without '
      '<!--_html_template_start_--> / <!--_html_template_end_--> markers. '
      'Use .innerHTML="${this.i18nAdvanced(...)}" instead'
    )

    errors = [
      _UNQUOTED_I18N_PLACEHOLDER_ERROR
      % {
        'placeholder': '$i18n{helperUnquotedAttr}',
        'tagName': 'div',
      },
      _UNQUOTED_I18N_PLACEHOLDER_ERROR
      % {
        'placeholder': '$i18n{unquotedAttr}',
        'tagName': 'div',
      },
      _UNQUOTED_I18N_PLACEHOLDER_ERROR
      % {
        'placeholder': '$i18n{singleQuotedAttr}',
        'tagName': 'div',
      },
      _UNQUOTED_I18N_PLACEHOLDER_ERROR
      % {
        'placeholder': '$i18n{unquotedAttrName}',
        'tagName': 'div',
      },
      _UNQUOTED_I18N_PLACEHOLDER_ERROR
      % {
        'placeholder': '$i18n{unquotedAttrNameWithValue}',
        'tagName': 'div',
      },
      _UNSAFE_I18N_PLACEHOLDER_ERROR
      % {
        'placeholder': '$i18n{srcdocAttr}',
        'context': "attribute 'srcdoc' on <iframe>",
      },
      _UNSAFE_I18N_PLACEHOLDER_ERROR
      % {
        'placeholder': '$i18n{onclickAttr}',
        'context': "attribute 'onclick' on <div>",
      },
      _UNSAFE_I18N_PLACEHOLDER_ERROR
      % {
        'placeholder': '$i18n{styleAttr}',
        'context': "attribute 'style' on <div>",
      },
      _UNSAFE_I18N_PLACEHOLDER_ERROR
      % {
        'placeholder': '$i18n{styleAfterExpr}',
        'context': "attribute 'style' on <div>",
      },
      _UNSAFE_I18N_PLACEHOLDER_ERROR
      % {
        'placeholder': '$i18n{dotInnerHtmlProp}',
        'context': "attribute '.innerHTML' on <div>",
      },
      _UNSAFE_I18N_PLACEHOLDER_ERROR
      % {
        'placeholder': '$i18n{scriptSrcAttr}',
        'context': "attribute 'src' on <script>",
      },
      _UNSAFE_I18N_PLACEHOLDER_ERROR
      % {
        'placeholder': '$i18n{scriptDotSrcProp}',
        'context': "attribute '.src' on <script>",
      },
      _UNSAFE_I18N_PLACEHOLDER_ERROR
      % {
        'placeholder': '$i18n{inStyleElem}',
        'context': '<style> element',
      },
      _UNSAFE_I18N_PLACEHOLDER_ERROR
      % {
        'placeholder': '$i18n{inScriptElem}',
        'context': '<script> element',
      },
      _UNSAFE_I18N_PLACEHOLDER_ERROR
      % {
        'placeholder': '$i18n{tagNameOpen}',
        'context': 'tag name',
      },
      _UNSAFE_I18N_PLACEHOLDER_ERROR
      % {
        'placeholder': '$i18n{tagNameClose}',
        'context': 'tag name',
      },
      _UNSAFE_I18N_PLACEHOLDER_ERROR
      % {
        'placeholder': '$i18n{partialOpenTag}',
        'context': 'tag name',
      },
      _UNSAFE_I18N_PLACEHOLDER_ERROR
      % {
        'placeholder': '$i18n{partialCloseTag}',
        'context': 'tag name',
      },
    ]
    for e in errors:
      self.assertTrue(
        e in str(context.exception), f'Didn\'t find expected error: {e}'
      )
    self.assertEqual(
      2, str(context.exception).count(_MISSING_I18N_HTML_IMPORT_ERROR)
    )
    self.assertEqual(
      1, str(context.exception).count(_MISSING_MARKERS_I18N_RAW_ERROR)
    )

    non_errors = [
      '$i18n{quotedAttr}',
      '$i18n{textContent}',
      '$i18n{quotedAfterExpr}',
      '$i18n{commentedAttr}',
      '$i18n{imgSrcAttr}',
      '$i18n{quotedLt}',
      '$i18n{inStyleFoo}',
    ]
    for e in non_errors:
      self.assertFalse(
        e in str(context.exception), f'Found unexpected error: {e}'
      )

  def testWebUiEslintPlugin_I18nHtmlImport(self):
    # Verify lit-element-structure catches `import {html}` from i18n_html.js
    # (both //resources/cr_elements/ and relative paths) in a .ts element file.
    for test_file in [
      "with_webui_plugin_i18n_html_import_ts_violations.ts",
      "with_webui_plugin_i18n_html_import_relative_ts_violations.ts",
    ]:
      with self.assertRaises(RuntimeError) as context:
        self._run_test([test_file])

      output = str(context.exception)
      self.assertTrue("@webui-eslint/lit-element-structure" in output)
      self.assertTrue(
        "Found import of html in file containing a CrLitElement subclass "
        "definition. Templates for CrLitElement subclasses belong in the "
        ".html.ts template file, not the class definition file" in output,
        f"Didn't find expected htmlImportInTsFile error in:\n{output}",
      )

    # Verify template rules (lit-element-template-structure,
    # lit-reactive-properties, lit-element-expressions, no-unsafe-i18n-html)
    # all activate when a .html.ts file imports `html` from
    # //resources/cr_elements/i18n_html.js.
    with self.assertRaises(RuntimeError) as context:
      self._run_test(
        [
          "with_webui_plugin_i18n_html_import_template_violations.ts",
          "with_webui_plugin_i18n_html_import_template_violations.html.ts",
        ]
      )

    output = str(context.exception)
    expected_errors = [
      "@webui-eslint/lit-element-template-structure",
      (
        "If statement found in getHtml() method. Use ternary statements for "
        "conditional rendering, and delegate more complex logic to the class "
        "definition file"
      ),
      "@webui-eslint/lit-reactive-properties",
      (
        "Missing Lit reactive property declaration for property "
        "'nonReactiveProp_' in class 'I18nHtmlTemplateViolationsElement'"
      ),
      "@webui-eslint/lit-element-expressions",
      (
        "Incorrect assignment to property 'reactiveStr_' using boolean "
        "attribute expression '?hidden='. Boolean attribute expressions "
        "should only be assigned to boolean properties. To bind to the "
        "truthiness of 'reactiveStr_', convert it to a boolean using '!!'"
      ),
      "@webui-eslint/no-unsafe-i18n-html",
      (
        "Unquoted i18n placeholder '$i18n{unquotedAttr}' inside <div> tag."
        ' Wrap attribute values in double quotes (e.g.'
        ' attr="$i18n{unquotedAttr}")'
      ),
      (
        "Unsafe i18n placeholder '$i18n{styleAttr}' in attribute 'style' on"
        " <div>. Use a Lit binding or static markup instead"
      ),
      (
        'Unnecessary <!--_html_template_start_--> / '
        '<!--_html_template_end_--> markers found when using i18n_html.js. '
        'Remove these markers to avoid double i18n replacement by C++'
      ),
      (
        '$i18nRaw{} is not supported when using i18n_html.js. Use '
        '.innerHTML="${this.i18nAdvanced(...)}" instead'
      ),
    ]
    for e in expected_errors:
      self.assertTrue(e in output, f"Didn't find expected error: {e}\n{output}")
    self.assertEqual(
      1,
      output.count(
        'Unnecessary <!--_html_template_start_--> / '
        '<!--_html_template_end_--> markers found when using i18n_html.js.'
      ),
    )
    self.assertFalse(
      'Found $i18n{} placeholder in a Lit template without' in output,
      f'Found unexpected missingI18nHtmlImport error in:\n{output}',
    )

  def testWebUiEslintPlugin_TestClearDomInSetup(self):
    self._run_test(
      ['with_webui_plugin_test_clear_dom_in_setup_valid_test.ts'],
      enable_webui_test_checks=True,
    )

    with self.assertRaises(RuntimeError) as context:
      self._run_test(
        ['with_webui_plugin_test_clear_dom_in_setup_violations_test.ts'],
        enable_webui_test_checks=True,
      )

    output = str(context.exception)
    self.assertIn('@webui-eslint/test-clear-dom-in-setup', output)
    self.assertEqual(
      2,
      output.count(
        'Use document.body.replaceChildren() instead of assigning '
        'trustedTypes.emptyHTML to document.body.innerHTML'
      ),
    )
    self.assertEqual(
      2,
      output.count(
        'Clear the DOM in setup() using document.body.replaceChildren() '
        'so state cannot leak between tests'
      ),
    )
    self.assertEqual(
      7,
      output.count(
        'Add a setup() hook that clears the DOM using '
        'document.body.replaceChildren() so every test runs in a clean DOM'
      ),
    )

  def testWebUiEslintPlugin_WebUiTestChecksOptInAndScoping(self):
    # Opt-in gating: violations in *_test.ts are not reported when
    # enable_webui_test_checks is False (default).
    self._run_test(
      ['with_webui_plugin_test_clear_dom_in_setup_violations_test.ts'],
      enable_webui_test_checks=False,
    )
    # File scoping: non-*_test.ts files are ignored even when
    # enable_webui_test_checks is True.
    self._run_test(
      ['with_webui_plugin_test_clear_dom_in_setup_non_test_file.ts'],
      enable_webui_test_checks=True,
    )


if __name__ == "__main__":
  unittest.main()
