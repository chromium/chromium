/**
 * Copyright 2026 Google LLC.
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *     http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */

import type {
  Bluetooth,
  BluetoothCommand as GeneratedBluetoothCommand,
  BluetoothEvent,
} from './generated/webdriver-bidi-bluetooth.js';

// TODO(https://crbug.com/40265040): Remove this file once
// https://github.com/whatwg/bluetooth/pull/672 merges and
// `tools/update_bidi_types.py` generates these definitions directly.
// Augments the generated namespace so regeneration does not drop the command.
declare module './generated/webdriver-bidi-bluetooth.js' {
  namespace Bluetooth {
    // Matches the proposed `bluetooth.SimulateGattMtuChange` CDDL command.
    export interface SimulateGattMtuChange {
      method: 'bluetooth.simulateGattMtuChange';
      params: Bluetooth.SimulateGattMtuChangeParameters;
    }

    // Matches `bluetooth.SimulateGattMtuChangeParameters` (`mtu` is `uint`).
    export interface SimulateGattMtuChangeParameters {
      context: string;
      address: string;
      mtu: number;
    }
  }
}

// Re-export the augmented namespace and event union without copying definitions.
export type {Bluetooth, BluetoothEvent};

// Extends the generated command union with the pending MTU change command.
export type BluetoothCommand =
  GeneratedBluetoothCommand | Bluetooth.SimulateGattMtuChange;
