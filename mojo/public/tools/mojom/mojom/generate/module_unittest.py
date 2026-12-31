# Copyright 2014 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

import pickle
import unittest

from mojom.generate import generator
from mojom.generate import module as mojom
from mojom.generate import pack


class ModuleTest(unittest.TestCase):
  def testNonInterfaceAsPendingReceiver(self):
    module = mojom.Module('test_module', 'test_namespace')
    struct = mojom.Struct('TestStruct', module=module)
    with self.assertRaises(Exception) as e:
      mojom.PendingReceiver(struct)
    self.assertEqual(
      e.exception.__str__(),
      'pending_receiver<T> requires T to be an interface type. '
      'Got \'x:TestStruct\'',
    )

  def testNonInterfaceAsPendingRemote(self):
    module = mojom.Module('test_module', 'test_namespace')
    struct = mojom.Struct('TestStruct', module=module)
    with self.assertRaises(Exception) as e:
      mojom.PendingRemote(struct)
    self.assertEqual(
      e.exception.__str__(),
      'pending_remote<T> requires T to be an interface type. '
      'Got \'x:TestStruct\'',
    )

  def testNonInterfaceAsPendingAssociatedReceiver(self):
    module = mojom.Module('test_module', 'test_namespace')
    struct = mojom.Struct('TestStruct', module=module)
    with self.assertRaises(Exception) as e:
      mojom.PendingAssociatedReceiver(struct)
    self.assertEqual(
      e.exception.__str__(),
      'pending_associated_receiver<T> requires T to be an interface type. '
      'Got \'x:TestStruct\'',
    )

  def testNonInterfaceAsPendingAssociatedRemote(self):
    module = mojom.Module('test_module', 'test_namespace')
    struct = mojom.Struct('TestStruct', module=module)
    with self.assertRaises(Exception) as e:
      mojom.PendingAssociatedRemote(struct)
    self.assertEqual(
      e.exception.__str__(),
      'pending_associated_remote<T> requires T to be an interface type. '
      'Got \'x:TestStruct\'',
    )

  def testContainsHandles(self):
    module = mojom.Module('test_module', 'test_namespace')
    iface = mojom.Interface('TestInterface', module=module)
    iface.AddMethod('WithHandle').AddParameter('h', mojom.HANDLE)
    remote = mojom.PendingRemote(iface)

    # Leaf kinds: primitive, interface endpoint (not a handle), and handle.
    self.assertFalse(mojom.ContainsHandles(mojom.INT32))
    self.assertFalse(mojom.ContainsHandles(remote))
    self.assertTrue(mojom.ContainsHandles(mojom.HANDLE))

    # Container traversal: struct, union, array, map (key & value), hash_map.
    handle_struct = mojom.Struct('HandleStruct', module=module)
    handle_struct.AddField('h', mojom.HANDLE)
    clean_union = mojom.Union('CleanUnion', module=module)
    clean_union.AddField('r', remote)
    handle_union = mojom.Union('HandleUnion', module=module)
    handle_union.AddField('h', mojom.HANDLE)

    self.assertTrue(mojom.ContainsHandles(handle_struct))
    self.assertFalse(mojom.ContainsHandles(clean_union))
    self.assertTrue(mojom.ContainsHandles(handle_union))
    self.assertFalse(mojom.ContainsHandles(mojom.Array(remote)))
    self.assertTrue(mojom.ContainsHandles(mojom.Array(mojom.HANDLE)))
    self.assertFalse(mojom.ContainsHandles(mojom.Map(mojom.INT32, mojom.INT32)))
    self.assertTrue(mojom.ContainsHandles(mojom.Map(mojom.INT32, mojom.HANDLE)))
    self.assertTrue(
      mojom.ContainsHandles(mojom.Map(handle_struct, mojom.INT32))
    )
    self.assertTrue(
      mojom.ContainsHandles(mojom.HashMap(mojom.STRING, mojom.HANDLE))
    )

    # Cycle detection (also covers non-matching struct traversal).
    self_clean = mojom.Struct('SelfClean', module=module)
    self_clean.AddField('next', self_clean.MakeNullableKind())
    self.assertFalse(mojom.ContainsHandles(self_clean))

    # Anonymous kinds (spec is None) are deduplicated by identity, not spec.
    anon_clean = mojom.Struct()
    anon_handle = mojom.Struct()
    anon_handle.AddField('h', mojom.HANDLE)
    outer = mojom.Struct('Outer', module=module)
    outer.AddField('a', anon_clean)
    outer.AddField('b', anon_handle)
    self.assertTrue(mojom.ContainsHandles(outer))

  def testContainsHandlesOrInterfaces(self):
    module = mojom.Module('test_module', 'test_namespace')
    remote = mojom.PendingRemote(
      mojom.Interface('TestInterface', module=module)
    )

    self.assertFalse(mojom.ContainsHandlesOrInterfaces(mojom.INT32))
    self.assertTrue(mojom.ContainsHandlesOrInterfaces(mojom.HANDLE))
    self.assertTrue(mojom.ContainsHandlesOrInterfaces(remote))
    self.assertTrue(mojom.ContainsHandlesOrInterfaces(mojom.Array(remote)))

  def testContainsNativeStructs(self):
    module = mojom.Module('test_module', 'test_namespace')
    regular_struct = mojom.Struct('RegularStruct', module=module)
    regular_struct.AddField('x', mojom.INT32)
    native_enum = mojom.Enum('NativeEnum', module=module)
    native_enum.native_only = True
    native_struct = mojom.Struct('NativeStruct', module=module)
    native_struct.native_only = True

    self.assertFalse(mojom.ContainsNativeStructs(native_enum))
    self.assertFalse(mojom.ContainsNativeStructs(regular_struct))
    self.assertTrue(mojom.ContainsNativeStructs(native_struct))
    self.assertTrue(mojom.ContainsNativeStructs(mojom.Array(native_struct)))

  def testPrimitivesIsFrozenset(self):
    self.assertIsInstance(mojom.PRIMITIVES, frozenset)
    self.assertIn(mojom.INT32, mojom.PRIMITIVES)
    self.assertIn(mojom.NULLABLE_STRING, mojom.PRIMITIVES)
    self.assertNotIn(mojom.Struct('NotPrimitive'), mojom.PRIMITIVES)

  def testLazyStructBytes(self):
    def describe(layout):
      return [
        (b.is_padding, [f.field.mojom_name for f in b.packed_fields])
        for b in layout
      ]

    module = mojom.Module('lazy.mojom', 'lazy')
    struct = module.AddStruct('Point')
    struct.AddField('x', mojom.INT32)
    struct.AddField('y', mojom.BOOL)

    generator.AddComputedData(module)
    self.assertNotIn('bytes', struct.__dict__)

    # Pickling before access omits bytes; unpickled struct computes lazily.
    restored = pickle.loads(pickle.dumps(struct))
    self.assertNotIn('bytes', restored.__dict__)

    expected = pack.GetByteLayout(struct.packed)
    layout = struct.bytes
    self.assertEqual(describe(layout), describe(expected))
    self.assertIs(struct.bytes, layout)
    self.assertEqual(describe(restored.bytes), describe(expected))
