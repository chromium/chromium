// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef EXTENSIONS_BROWSER_API_WEBCAM_PRIVATE_VISCA_WEBCAM_H_
#define EXTENSIONS_BROWSER_API_WEBCAM_PRIVATE_VISCA_WEBCAM_H_

#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "base/containers/circular_deque.h"
#include "base/functional/callback.h"
#include "base/memory/weak_ptr.h"
#include "extensions/browser/api/serial/serial_connection.h"
#include "extensions/browser/api/webcam_private/webcam.h"
#include "extensions/common/api/serial.h"
#include "extensions/common/extension_id.h"

namespace extensions {

class ViscaWebcam : public Webcam {
 public:
  ViscaWebcam();

  ViscaWebcam(const ViscaWebcam&) = delete;
  ViscaWebcam& operator=(const ViscaWebcam&) = delete;

  using OpenCompleteCallback = base::OnceCallback<void(bool)>;

  // Open and initialize the web camera. This is done by the following three
  // steps (in order): 1. Open the serial port; 2. Request address; 3. Clear the
  // command buffer. After these three steps complete, `open_callback` will be
  // invoked once. It is the caller's responsibility to keep this ViscaWebcam
  // alive until `open_callback` runs.
  void Open(const ExtensionId& extension_id,
            api::SerialPortManager* port_manager,
            const std::string& path,
            OpenCompleteCallback open_callback);

 private:
  friend class ViscaWebcamTest;

  enum InquiryType {
    INQUIRY_PAN,
    INQUIRY_TILT,
    INQUIRY_ZOOM,
    INQUIRY_FOCUS,
  };

  using CommandCompleteCallback =
      base::OnceCallback<void(bool, const std::vector<char>&)>;

  // Private because Webcam is base::RefCounted.
  ~ViscaWebcam() override;

  // Callback function that will be called after the serial connection open
  // attempt completes.
  void OnConnected(OpenCompleteCallback open_callback, bool success);

  // Callback function that will be called after the address has been set.
  static void OnAddressSetCompleted(base::WeakPtr<ViscaWebcam> weak_this,
                                    OpenCompleteCallback open_callback,
                                    bool success,
                                    const std::vector<char>& response);

  // Callback function that will be called after the command buffer has been
  // cleared.
  static void OnClearAllCompleted(OpenCompleteCallback open_callback,
                                  bool success,
                                  const std::vector<char>& response);

  // Send or queue a command and wait for the camera's response.
  void Send(const std::vector<char>& command, CommandCompleteCallback callback);
  void OnSendCompleted(uint32_t bytes_sent, api::serial::SendError error);
  void OnReceiveEvent(std::vector<uint8_t> data,
                      api::serial::ReceiveError error);
  void CompleteCurrentCommand(bool success, const std::vector<char>& response);

  // Callback function that will be called after the send and reply of a command
  // are both completed.
  static void OnCommandCompleted(const SetPTZCompleteCallback& callback,
                                 bool success,
                                 const std::vector<char>& response);
  // Callback function that will be called after the send and reply of an
  // inquiry are both completed.
  static void OnInquiryCompleted(base::WeakPtr<ViscaWebcam> weak_this,
                                 InquiryType type,
                                 const GetPTZCompleteCallback& callback,
                                 bool success,
                                 const std::vector<char>& response);

  void ProcessNextCommand();

  // Webcam Overrides:
  void GetPan(const GetPTZCompleteCallback& callback) override;
  void GetTilt(const GetPTZCompleteCallback& callback) override;
  void GetZoom(const GetPTZCompleteCallback& callback) override;
  void GetFocus(const GetPTZCompleteCallback& callback) override;
  void SetPan(int value,
              int pan_speed,
              const SetPTZCompleteCallback& callback) override;
  void SetTilt(int value,
               int tilt_speed,
               const SetPTZCompleteCallback& callback) override;
  void SetZoom(int value, const SetPTZCompleteCallback& callback) override;
  void SetPanDirection(PanDirection direction,
                       int pan_speed,
                       const SetPTZCompleteCallback& callback) override;
  void SetTiltDirection(TiltDirection direction,
                        int tilt_speed,
                        const SetPTZCompleteCallback& callback) override;
  void Reset(bool pan,
             bool tilt,
             bool zoom,
             const SetPTZCompleteCallback& callback) override;
  void SetHome(const SetPTZCompleteCallback& callback) override;
  void SetFocus(int value, const SetPTZCompleteCallback& callback) override;
  void SetAutofocusState(AutofocusState state,
                         const SetPTZCompleteCallback& callback) override;
  void RestoreCameraPreset(int preset_number,
                           const SetPTZCompleteCallback& callback) override;
  void SetCameraPreset(int preset_number,
                       const SetPTZCompleteCallback& callback) override;

  // Used only in unit tests in place of Open().
  void OpenForTesting(std::unique_ptr<SerialConnection> serial_connection);

  // Used only in unit tests to retrieve `serial_connection_` since this class
  // owns it.
  SerialConnection* GetSerialConnectionForTesting();

  std::unique_ptr<SerialConnection> serial_connection_;

  // Stores the response for the current command.
  std::vector<char> data_buffer_;

  // True while a command is being sent, awaiting a response, or completing.
  bool command_in_flight_ = false;

  // True only after StartPolling() has been called for the current command and
  // before a terminal response or error pauses polling.
  bool waiting_for_response_ = false;

  // Callback for the currently in-flight command, if any.
  CommandCompleteCallback current_command_callback_;

  // Queues commands till the current command completes.
  base::circular_deque<std::pair<std::vector<char>, CommandCompleteCallback>>
      commands_;

  // Visca webcam always get/set pan-tilt together. `pan` and `tilt` are used to
  // store the current value of pan and tilt positions.
  int pan_ = 0;
  int tilt_ = 0;

  base::WeakPtrFactory<ViscaWebcam> weak_ptr_factory_{this};
};

}  // namespace extensions

#endif  // EXTENSIONS_BROWSER_API_WEBCAM_PRIVATE_VISCA_WEBCAM_H_
