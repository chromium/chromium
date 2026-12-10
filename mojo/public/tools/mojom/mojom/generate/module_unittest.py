# Copyright 2014 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

import unittest

from mojom.generate import module as mojom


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

  def testMethodNeedsRemoteAndReceiverKindUsesIdentity(self):
    module_a = mojom.Module('a.mojom', 'a')
    module_b = mojom.Module('b.mojom', 'b')
    iface_a = module_a.AddInterface('Page')
    iface_b = module_b.AddInterface('Page')
    # Same name and methods, so `iface_a == iface_b`, but distinct interfaces.
    self.assertEqual(iface_a, iface_b)

    caller = module_b.AddInterface('Caller')
    remote_method = caller.AddMethod('PassRemote')
    remote_method.AddParameter('remote', mojom.PendingRemote(iface_a))
    receiver_method = caller.AddMethod('PassReceiver')
    receiver_method.AddParameter('receiver', mojom.PendingReceiver(iface_a))

    self.assertTrue(mojom.MethodNeedsRemoteKind(remote_method, iface_a))
    self.assertFalse(mojom.MethodNeedsRemoteKind(remote_method, iface_b))
    self.assertTrue(mojom.MethodNeedsReceiverKind(receiver_method, iface_a))
    self.assertFalse(mojom.MethodNeedsReceiverKind(receiver_method, iface_b))
