# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

import tempfile
import unittest

from generators import mojom_ts_generator
from mojom.generate import module as mojom
from mojom.generate import template_expander
from mojom.generate import translate
from mojom.parse import parser


class _MockModule:
  def __init__(self, path, webui_module_path=None, imported_kinds=None):
    self.path = path
    self.metadata = {}
    if webui_module_path is not None:
      self.metadata['webui_module_path'] = webui_module_path
    self.imported_kinds = imported_kinds or {}


class _MockKind:
  def __init__(self, name, module):
    self.name = name
    self.module = module


def _AddInterface(module, name):
  interface = module.AddInterface(name)
  interface.name = name
  return interface


def _AddMethod(interface, name, parameter_kinds):
  method = interface.AddMethod(name)
  method.name = name
  for index, kind in enumerate(parameter_kinds):
    method.AddParameter('param%d' % index, kind)
  return method


# Returns a module in `namespace` with `Page`, `PageHandler` and a
# `PageHandlerFactory` that creates them.
def _CreateModuleWithFactory(namespace):
  module = mojom.Module('%s.mojom' % namespace, mojom_namespace=namespace)
  module.namespace = namespace
  page = _AddInterface(module, 'Page')
  handler = _AddInterface(module, 'PageHandler')
  _AddMethod(
    _AddInterface(module, 'PageHandlerFactory'),
    'CreatePageHandler',
    [mojom.PendingRemote(page), mojom.PendingReceiver(handler)],
  )
  return module, page, handler


class MojomTsGeneratorTest(unittest.TestCase):
  def test_get_webui_module_path(self):
    self.assertIsNone(
      mojom_ts_generator._GetWebUiModulePath(_MockModule('a.mojom'))
    )
    self.assertEqual(
      mojom_ts_generator._GetWebUiModulePath(
        _MockModule('a.mojom', webui_module_path='')
      ),
      '/',
    )
    self.assertEqual(
      mojom_ts_generator._GetWebUiModulePath(
        _MockModule('a.mojom', webui_module_path='/')
      ),
      '/',
    )
    self.assertEqual(
      mojom_ts_generator._GetWebUiModulePath(
        _MockModule('a.mojom', webui_module_path='sub/dir')
      ),
      '/sub/dir/',
    )
    self.assertEqual(
      mojom_ts_generator._GetWebUiModulePath(
        _MockModule('a.mojom', webui_module_path='/sub/dir/')
      ),
      '/sub/dir/',
    )
    self.assertEqual(
      mojom_ts_generator._GetWebUiModulePath(
        _MockModule(
          'a.mojom', webui_module_path='chrome://resources/mojo/url/mojom'
        )
      ),
      'chrome://resources/mojo/url/mojom/',
    )
    self.assertEqual(
      mojom_ts_generator._GetWebUiModulePath(
        _MockModule('a.mojom', webui_module_path='REPO_PATHS')
      ),
      'REPO_PATHS',
    )

  def test_root_module_imports(self):
    shared_module = _MockModule(
      'mojo/public/mojom/base/time.mojom',
      webui_module_path='chrome://resources/mojo/mojo/public/mojom/base',
    )
    cr_components_module = _MockModule(
      'ui/webui/resources/cr_components/foo/component.mojom',
      webui_module_path='chrome://resources/cr_components/foo/',
    )
    root_dependency_module = _MockModule(
      'chrome/browser/foo/bar.mojom', webui_module_path='/'
    )
    subpath_dependency_module = _MockModule(
      'chrome/browser/foo/subpath.mojom', webui_module_path='/sub/dir'
    )
    time_kind = _MockKind('Time', shared_module)
    component_kind = _MockKind('Component', cr_components_module)
    bar_kind = _MockKind('Bar', root_dependency_module)
    subpath_kind = _MockKind('Subpath', subpath_dependency_module)

    module = _MockModule(
      'chrome/browser/ui/webui/baz/baz.mojom',
      webui_module_path='/',
      imported_kinds={
        'time': time_kind,
        'component': component_kind,
        'bar': bar_kind,
        'subpath': subpath_kind,
      },
    )
    generator = mojom_ts_generator.Generator(module)
    self.assertEqual(
      generator._GetJsModuleImports(),
      {
        '//resources/mojo/mojo/public/mojom/base/time.mojom-webui.js': [
          time_kind
        ],
        '//resources/cr_components/foo/component.mojom-webui.js': [
          component_kind
        ],
        './bar.mojom-webui.js': [bar_kind],
        './sub/dir/subpath.mojom-webui.js': [subpath_kind],
      },
    )

  def test_subpath_module_imports(self):
    shared_module = _MockModule(
      'mojo/public/mojom/base/time.mojom',
      webui_module_path='chrome://resources/mojo/mojo/public/mojom/base',
    )
    root_dependency_module = _MockModule(
      'chrome/browser/foo/bar.mojom', webui_module_path='/'
    )
    same_subpath_dependency_module = _MockModule(
      'chrome/browser/foo/subpath.mojom', webui_module_path='/sub/dir'
    )
    time_kind = _MockKind('Time', shared_module)
    bar_kind = _MockKind('Bar', root_dependency_module)
    subpath_kind = _MockKind('Subpath', same_subpath_dependency_module)

    module = _MockModule(
      'chrome/browser/ui/webui/baz/baz.mojom',
      webui_module_path='/sub/dir',
      imported_kinds={
        'time': time_kind,
        'bar': bar_kind,
        'subpath': subpath_kind,
      },
    )
    generator = mojom_ts_generator.Generator(module)
    self.assertEqual(
      generator._GetJsModuleImports(),
      {
        '//resources/mojo/mojo/public/mojom/base/time.mojom-webui.js': [
          time_kind
        ],
        '../../bar.mojom-webui.js': [bar_kind],
        './subpath.mojom-webui.js': [subpath_kind],
      },
    )

  def test_shared_module_imports_shared_module(self):
    base_module = _MockModule(
      'mojo/public/mojom/base/unguessable_token.mojom',
      webui_module_path='chrome://resources/mojo/mojo/public/mojom/base',
    )
    token_kind = _MockKind('UnguessableToken', base_module)

    url_module = _MockModule(
      'url/mojom/origin.mojom',
      webui_module_path='chrome://resources/mojo/url/mojom',
      imported_kinds={'token': token_kind},
    )
    generator = mojom_ts_generator.Generator(url_module)
    self.assertEqual(
      generator._GetJsModuleImports(),
      {
        '../../mojo/public/mojom/base/unguessable_token.mojom-webui.js': [
          token_kind
        ],
      },
    )

  def test_missing_dependency_webui_module_path_fails(self):
    dependency_without_webui = _MockModule('chrome/browser/foo/bar.mojom')
    bar_kind = _MockKind('Bar', dependency_without_webui)

    module = _MockModule(
      'chrome/browser/ui/webui/baz/baz.mojom',
      webui_module_path='/',
      imported_kinds={'bar': bar_kind},
    )
    generator = mojom_ts_generator.Generator(module)
    with self.assertRaises(AssertionError):
      generator._GetJsModuleImports()

  def test_repo_paths_module_imports(self):
    shared_module = _MockModule(
      'mojo/public/mojom/base/time.mojom',
      webui_module_path='chrome://resources/mojo/mojo/public/mojom/base',
    )
    dependency_module = _MockModule(
      'chrome/browser/foo/bar.mojom', webui_module_path='REPO_PATHS'
    )
    time_kind = _MockKind('Time', shared_module)
    bar_kind = _MockKind('Bar', dependency_module)

    module = _MockModule(
      'chrome/browser/ui/webui/baz/baz.mojom',
      webui_module_path='REPO_PATHS',
      imported_kinds={'time': time_kind, 'bar': bar_kind},
    )
    generator = mojom_ts_generator.Generator(module)
    self.assertEqual(
      generator._GetJsModuleImports(),
      {
        'mojo/public/mojom/base/time.mojom-webui.js': [time_kind],
        'chrome/browser/foo/bar.mojom-webui.js': [bar_kind],
      },
    )

  def _run_bindings_and_proxy_imports_test(
    self, webui_module_path, expected_bindings, expected_proxy
  ):
    mojom_source = """
      module test_ns;
      interface Page {};
      interface PageHandler {};
      interface PageHandlerFactory {
        CreatePageHandler(pending_remote<Page> page,
                          pending_receiver<PageHandler> handler);
      };
    """
    with tempfile.TemporaryDirectory() as bytecode_dir:
      template_expander.PrecompileTemplates(
        {'ts': mojom_ts_generator}, bytecode_dir
      )
      tree = parser.Parse(mojom_source, 'test_ns.mojom')
      module = translate.OrderedModule(tree, 'test_ns.mojom', {})
      module.metadata['webui_module_path'] = webui_module_path
      module.Stylize(mojom_ts_generator.TypeScriptStylizer())
      generator = mojom_ts_generator.Generator(
        module, bytecode_path=bytecode_dir
      )
      module_output = generator._GenerateWebUiModule()
      converters_output = generator._GenerateConverterInterfaces()

      self.assertIn(
        f"import {{mojo}} from '{expected_bindings}';", module_output
      )
      self.assertIn(
        f"import {{MojoBrowserProxyFactory}} from '{expected_proxy}';",
        module_output,
      )
      self.assertIn(
        f"import {{mojo}} from '{expected_bindings}';", converters_output
      )
      return module_output, converters_output

  def test_bindings_and_proxy_imports_repo_paths(self):
    module_output, converters_output = (
      self._run_bindings_and_proxy_imports_test(
        'REPO_PATHS',
        'mojo/public/js/bindings.js',
        'ui/webui/resources/mojo/mojo_browser_proxy.js',
      )
    )
    self.assertNotIn('//resources/mojo/', module_output)
    self.assertNotIn('//resources/mojo/', converters_output)

  def test_bindings_and_proxy_imports_root_path(self):
    self._run_bindings_and_proxy_imports_test(
      '/',
      '//resources/mojo/mojo/public/js/bindings.js',
      '//resources/mojo/mojo_browser_proxy.js',
    )

  def test_bindings_and_proxy_imports_shared_mojo_path(self):
    self._run_bindings_and_proxy_imports_test(
      'chrome://resources/mojo/url/mojom',
      '//resources/mojo/mojo/public/js/bindings.js',
      '../../mojo_browser_proxy.js',
    )

  def test_non_repo_paths_module_importing_repo_paths_dependency_fails(self):
    repo_paths_dependency_module = _MockModule(
      'components/tab_groups/public/mojom/tab_group_types.mojom',
      webui_module_path='REPO_PATHS',
    )
    color_kind = _MockKind('Color', repo_paths_dependency_module)

    legacy_module = _MockModule(
      'chrome/browser/ui/webui/foo/foo.mojom',
      webui_module_path='/',
      imported_kinds={'color': color_kind},
    )
    generator = mojom_ts_generator.Generator(legacy_module)
    with self.assertRaisesRegex(AssertionError, 'webui_module_path'):
      generator._GetJsModuleImports()

  def test_imports_for_interface_named_like_factory_handler(self):
    _, imported_page, imported_handler = _CreateModuleWithFactory('imported')
    module, _, _ = _CreateModuleWithFactory('importing')
    # Passes the imported interfaces the other way around than a factory does.
    _AddMethod(
      _AddInterface(module, 'Client'),
      'Bind',
      [
        mojom.PendingRemote(imported_handler),
        mojom.PendingReceiver(imported_page),
      ],
    )

    generator = mojom_ts_generator.Generator(module)
    self.assertEqual(
      [i.name for i in generator._GetImportsForKind(imported_handler)],
      ['PageHandlerRemote'],
    )
    self.assertEqual(
      [i.name for i in generator._GetImportsForKind(imported_page)],
      ['PagePendingReceiver'],
    )

  def test_imports_for_imported_factory_handler(self):
    _, imported_page, imported_handler = _CreateModuleWithFactory('imported')
    module = mojom.Module('importing.mojom', mojom_namespace='importing')
    module.namespace = 'importing'
    _AddMethod(
      _AddInterface(module, 'PageHandlerFactory'),
      'CreatePageHandler',
      [
        mojom.PendingRemote(imported_page),
        mojom.PendingReceiver(imported_handler),
      ],
    )

    generator = mojom_ts_generator.Generator(module)
    self.assertEqual(
      [i.name for i in generator._GetImportsForKind(imported_handler)],
      [
        'PageHandlerInterface',
        'PageHandlerRemote',
        'PageHandlerPendingReceiver',
      ],
    )
    self.assertEqual(
      [i.name for i in generator._GetImportsForKind(imported_page)],
      ['PageCallbackRouter', 'PageRemote', 'PagePendingReceiver'],
    )

  def test_imports_for_nested_containers_and_responses(self):
    imported_mod = mojom.Module('imported.mojom', mojom_namespace='imported')
    imported_mod.namespace = 'imported'
    arr_remote_iface = _AddInterface(imported_mod, 'ArrRemote')
    struct_recv_iface = _AddInterface(imported_mod, 'StructRecv')
    map_assoc_remote_iface = _AddInterface(imported_mod, 'MapAssocRemote')
    resp_union_recv_iface = _AddInterface(imported_mod, 'RespUnionRecv')
    unused_iface = _AddInterface(imported_mod, 'Unused')

    # Identically named interface in a second module must not collide by `==`.
    other_mod = mojom.Module('other.mojom', mojom_namespace='other')
    other_mod.namespace = 'other'
    other_arr_remote_iface = _AddInterface(other_mod, 'ArrRemote')
    self.assertEqual(arr_remote_iface, other_arr_remote_iface)

    module = mojom.Module('main.mojom', mojom_namespace='main')
    module.namespace = 'main'

    holder = module.AddStruct('Holder')
    holder.name = 'Holder'
    holder.AddField('recv', mojom.PendingReceiver(struct_recv_iface))

    resp_union = module.AddUnion('RespUnion')
    resp_union.name = 'RespUnion'
    resp_union.AddField(
      'assoc_recv', mojom.PendingAssociatedReceiver(resp_union_recv_iface)
    )

    caller = _AddInterface(module, 'Caller')
    method = _AddMethod(
      caller,
      'DoWork',
      [
        mojom.Array(mojom.PendingRemote(arr_remote_iface)),
        holder,
        mojom.HashMap(
          mojom.STRING, mojom.PendingAssociatedRemote(map_assoc_remote_iface)
        ),
      ],
    )
    method.AddResponseParameter('result', resp_union)

    generator = mojom_ts_generator.Generator(module)
    self.assertEqual(
      [i.name for i in generator._GetImportsForKind(arr_remote_iface)],
      ['ArrRemoteRemote'],
    )
    self.assertEqual(
      [i.name for i in generator._GetImportsForKind(other_arr_remote_iface)],
      [],
    )
    self.assertEqual(
      [i.name for i in generator._GetImportsForKind(struct_recv_iface)],
      ['StructRecvPendingReceiver'],
    )
    self.assertEqual(
      [i.name for i in generator._GetImportsForKind(map_assoc_remote_iface)],
      ['MapAssocRemoteRemote'],
    )
    self.assertEqual(
      [i.name for i in generator._GetImportsForKind(resp_union_recv_iface)],
      ['RespUnionRecvPendingReceiver'],
    )
    self.assertEqual(generator._GetImportsForKind(unused_iface), [])

  def test_get_typemap_import(self):
    self.assertEqual(
      mojom_ts_generator._GetTypemapImport(
        {'converter_import': 'dir/sub/my_converter.ts'}
      ),
      'my_converter.js',
    )
    self.assertEqual(
      mojom_ts_generator._GetTypemapImport(
        {'converter_import': 'dir/foo.mojom-converters.ts'}
      ),
      'foo.mojom-converters.js',
    )

  def test_resolve_relative_import_path(self):
    module = mojom.Module('a/b/main.mojom', mojom_namespace='main')
    module.metadata['webui_module_path'] = '/a/b'
    generator = mojom_ts_generator.Generator(module)
    self.assertEqual(
      generator._ResolveImportPath('/a/b/sibling.mojom-webui.js'),
      './sibling.mojom-webui.js',
    )
    self.assertEqual(
      generator._ResolveImportPath('/a/c/my file.mojom-webui.js'),
      '../c/my%20file.mojom-webui.js',
    )


if __name__ == '__main__':
  unittest.main()
