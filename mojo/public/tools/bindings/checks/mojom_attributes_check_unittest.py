# Copyright 2022 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.


import mojom.generate.check as check
from mojom_bindings_generator import LoadChecks, _Generate
from mojom_parser_test_case import MojomParserTestCase


class FakeArgs:
  """Fakes args to _Generate - intention is to do just enough to run checks"""

  def __init__(self, tester, files=None):
    """`tester` is MojomParserTestCase for paths.
    `files` will have tester path added."""
    self.checks_string = 'attributes'
    self.depth = tester.GetPath('')
    self.filelist = None
    self.filename = [tester.GetPath(x) for x in files]
    self.gen_directories = tester.GetPath('gen')
    self.generators_string = ''
    self.import_directories = []
    self.output_dir = tester.GetPath('out')
    self.scrambled_message_id_salts = None
    self.scrambled_message_id_salt_paths = None
    self.typemaps = []
    self.variant = 'none'


class MojoBindingsCheckTest(MojomParserTestCase):
  def _ParseAndGenerate(self, mojoms):
    self.ParseMojoms(mojoms)
    args = FakeArgs(self, files=mojoms)
    _Generate(args, {})

  def _testValid(self, filename, content):
    self.WriteFile(filename, content)
    self._ParseAndGenerate([filename])

  def _testThrows(self, filename, content, regexp):
    mojoms = []
    self.WriteFile(filename, content)
    mojoms.append(filename)
    with self.assertRaisesRegex(check.CheckException, regexp):
      self._ParseAndGenerate(mojoms)

  def testLoads(self):
    """Validate that the check is registered under the expected name."""
    check_modules = LoadChecks('attributes')
    self.assertTrue(check_modules['attributes'])

  def testNoAnnotations(self):
    # Undecorated mojom should be fine.
    self._testValid(
      "a.mojom",
      """
      module a;
      struct Bar { int32 a; };
      enum Hello { kValue };
      union Thingy { Bar b; Hello hi; };
      interface Foo {
        Foo(int32 a, Hello hi, Thingy t) => (Bar b);
      };
    """,
    )

  def testValidAnnotations(self):
    # Obviously this is meaningless and won't generate, but it should pass
    # the attribute check's validation.
    self._testValid(
      "a.mojom",
      """
      [JavaConstantsClassName="FakeClass",JavaPackage="org.chromium.Fake",
      IncludeSendValidation]
      module mojo.test;
      [Stable, Extensible]
      enum Hello { [Default] kValue, kValue2, [MinVersion=2] kValue3 };
      [Native]
      enum NativeEnum {};
      [Stable,Extensible]
      union Thingy { Bar b; [Default]int32 c; Hello hi; };

      [Stable,RenamedFrom="module.other.Foo",
       Uuid="4C178401-4B07-4C2E-9255-5401A943D0C7"]
      struct Structure { Hello hi; };

      [ServiceSandbox=Hello.kValue,RequireContext=Hello.kValue,Stable,
       Uuid="2F17D7DD-865A-4B1C-9394-9C94E035E82F"]
      interface Foo {
        [AllowedContext=Hello.kValue]
        Foo@0(int32 a) => (int32 b);
        [MinVersion=2,Sync,UnlimitedSize,NoInterrupt]
        Bar@1(int32 b, [MinVersion=2]Structure? s) => (bool c);
      };

      [RuntimeFeature=test.mojom.FeatureName]
      interface FooFeatureControlled {};

      interface FooMethodFeatureControlled {
        [RuntimeFeature=test.mojom.FeatureName]
        MethodWithFeature() => (bool c);
      };

      interface FooMethodValidation {
        [SendValidation=test.mojom.FeatureName]
        MethodWithSendValidation(Thingy thing);
      };

      [VendorSpecified="foo=bar"]
      interface InterfaceWithVendorSpecifiedStringAttribute {
        Method();
      };
    """,
    )

  def testWrongModuleStable(self):
    contents = """
      // err: module cannot be Stable
      [Stable]
      module a;
      enum Hello { kValue, kValue2, kValue3 };
      enum NativeEnum {};
      struct Structure { Hello hi; };

      interface Foo {
        Foo(int32 a) => (int32 b);
        Bar(int32 b, Structure? s) => (bool c);
      };
    """
    self._testThrows(
      'b.mojom', contents, 'attribute Stable not allowed on module'
    )

  def testWrongEnumDefault(self):
    contents = """
      module a;
      // err: default should go on EnumValue not Enum.
      [Default=kValue]
      enum Hello { kValue, kValue2, kValue3 };
      enum NativeEnum {};
      struct Structure { Hello hi; };

      interface Foo {
        Foo(int32 a) => (int32 b);
        Bar(int32 b, Structure? s) => (bool c);
      };
    """
    self._testThrows(
      'b.mojom', contents, 'attribute Default not allowed on enum'
    )

  def testWrongStructMinVersion(self):
    contents = """
      module a;
      enum Hello { kValue, kValue2, kValue3 };
      enum NativeEnum {};
      // err: struct cannot have MinVersion.
      [MinVersion=2]
      struct Structure { Hello hi; };

      interface Foo {
        Foo(int32 a) => (int32 b);
        Bar(int32 b, Structure? s) => (bool c);
      };
    """
    self._testThrows(
      'b.mojom', contents, 'attribute MinVersion not allowed on struct'
    )

  def testWrongMethodRequireContext(self):
    contents = """
      module a;
      enum Hello { kValue, kValue2, kValue3 };
      enum NativeEnum {};
      struct Structure { Hello hi; };

      interface Foo {
        // err: RequireContext is for interfaces.
        [RequireContext=Hello.kValue]
        Foo(int32 a) => (int32 b);
        Bar(int32 b, Structure? s) => (bool c);
      };
    """
    self._testThrows(
      'b.mojom', contents, 'RequireContext not allowed on method'
    )

  def testWrongMethodRequireContext(self):  # noqa: F811
    # crbug.com/1230122
    contents = """
      module a;
      interface Foo {
        // err: sync not Sync.
        [sync]
        Foo(int32 a) => (int32 b);
      };
    """
    self._testThrows(
      'b.mojom', contents, 'attribute sync not allowed.*Did you mean: Sync'
    )

  def testStableExtensibleEnum(self):
    # crbug.com/1193875
    contents = """
      module a;
      [Stable]
      enum Foo {
        kDefaultVal,
        kOtherVal = 2,
      };
    """
    self._testThrows(
      'a.mojom', contents, 'Extensible.*?required.*?Stable.*?enum'
    )

  def testUnverifiedValidOnRequestParameter(self):
    self._testValid(
      'a.mojom',
      """
      module mojo.test;
      [Native]
      enum NativeEnum;
      interface Helper {
        DoWork(handle<platform> h);
      };
      struct S {
        pending_remote<Helper> r;
      };
      interface Foo {
        Bar([Unverified] int32 a,
            [Unverified] S s,
            [Unverified] NativeEnum e,
            handle<platform> direct_handle) => (int32 b);
      };
    """,
    )

  def testUnverifiedDisallowedOnHandles(self):
    for handle_type in ('handle<platform>', 'handle<platform>?'):
      with self.subTest(handle_type=handle_type):
        contents = f"""
          module a;
          interface Foo {{
            Bar([Unverified] {handle_type} h);
          }};
        """
        self._testThrows(
          'a.mojom',
          contents,
          r'attribute Unverified not allowed on handle parameter Foo\.Bar\.h',
        )

    for handle_type in ('handle', 'handle?'):
      with self.subTest(handle_type=handle_type):
        contents = f"""
          module test.mojom;
          interface UntypedHandleInterfaceForUnitTests {{
            Bar([Unverified] {handle_type} h);
          }};
        """
        self._testThrows(
          'untyped.mojom',
          contents,
          r'attribute Unverified not allowed on handle parameter '
          r'UntypedHandleInterfaceForUnitTests\.Bar\.h',
        )

  def testUnverifiedDisallowedOnNestedHandles(self):
    contents = """
      module a;
      struct S { handle<platform> h; };
      interface Foo {
        Bar([Unverified] S p);
      };
    """
    self._testThrows(
      'a.mojom',
      contents,
      r'attribute Unverified not allowed on handle-containing parameter '
      r'Foo\.Bar\.p',
    )

  def testUnverifiedDisallowedOnNativeStructs(self):
    self._testThrows(
      'native_top.mojom',
      """
      module mojo.test;
      [Native]
      struct TestNativeStructWithAttachmentsMojom;
      interface Foo {
        Bar([Unverified] TestNativeStructWithAttachmentsMojom s);
      };
    """,
      r'attribute Unverified not allowed on \[Native\] struct parameter '
      r'Foo\.Bar\.s',
    )
    self._testThrows(
      'native_nested.mojom',
      """
      module mojo.test;
      [Native]
      struct TestNativeStructWithAttachmentsMojom;
      struct Wrapper {
        TestNativeStructWithAttachmentsMojom native_s;
      };
      interface Foo {
        Bar([Unverified] Wrapper w);
      };
    """,
      r'attribute Unverified not allowed on \[Native\] struct-containing '
      r'parameter Foo\.Bar\.w',
    )

  def testUnverifiedDisallowedOnInterfaceEndpoints(self):
    for endpoint_kind in (
      'pending_remote',
      'pending_receiver',
      'pending_associated_remote',
      'pending_associated_receiver',
    ):
      for suffix in ('', '?'):
        param_type = f'{endpoint_kind}<Helper>{suffix}'
        with self.subTest(param_type=param_type):
          contents = f"""
            module a;
            interface Helper {{}};
            interface Foo {{
              Bar([Unverified] {param_type} p);
            }};
          """
          self._testThrows(
            'a.mojom',
            contents,
            rf'attribute Unverified not allowed on {endpoint_kind} parameter '
            rf'Foo\.Bar\.p',
          )

  def testUnverifiedDisallowedOnResponseParameter(self):
    contents = """
      module a;
      interface Foo {
        Bar(int32 a) => ([Unverified] int32 b);
      };
    """
    self._testThrows(
      'a.mojom',
      contents,
      'attribute Unverified not allowed on response parameter',
    )

  def testUnverifiedDisallowedOnStructField(self):
    contents = """
      module a;
      struct S {
        [Unverified] int32 a;
      };
    """
    self._testThrows(
      'a.mojom', contents, 'attribute Unverified not allowed on struct field'
    )

  def testUnverifiedDisallowedOnUnionField(self):
    contents = """
      module a;
      union U {
        [Unverified] int32 a;
      };
    """
    self._testThrows(
      'a.mojom', contents, 'attribute Unverified not allowed on union field'
    )

  def testUnverifiedDisallowedOnMethod(self):
    contents = """
      module a;
      interface Foo {
        [Unverified]
        Bar(int32 a);
      };
    """
    self._testThrows(
      'a.mojom', contents, 'attribute Unverified not allowed on method'
    )

  def testUnverifiedDisallowedOnInterface(self):
    contents = """
      module a;
      [Unverified]
      interface Foo {
        Bar(int32 a);
      };
    """
    self._testThrows(
      'a.mojom', contents, 'attribute Unverified not allowed on interface'
    )

  def testUnverifiedDisallowsExplicitValue(self):
    self._testThrows(
      'a.mojom',
      """
      module a;
      interface Foo {
        Bar([Unverified=False] int32 a);
      };
      """,
      'attribute Unverified on parameter Foo.Bar.a must not specify a value',
    )
    self._testThrows(
      'b.mojom',
      """
      module a;
      interface Foo {
        Bar([Unverified="x"] int32 a);
      };
      """,
      'attribute Unverified on parameter Foo.Bar.a must not specify a value',
    )
    self._testThrows(
      'c.mojom',
      """
      module a;
      interface Foo {
        Bar([Unverified=1] int32 a);
      };
      """,
      'attribute Unverified on parameter Foo.Bar.a must not specify a value',
    )
