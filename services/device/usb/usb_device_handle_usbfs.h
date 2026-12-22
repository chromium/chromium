// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef SERVICES_DEVICE_USB_USB_DEVICE_HANDLE_USBFS_H_
#define SERVICES_DEVICE_USB_USB_DEVICE_HANDLE_USBFS_H_

#include <list>
#include <map>
#include <memory>
#include <optional>
#include <vector>

#include "base/files/file_descriptor_watcher_posix.h"
#include "base/files/scoped_file.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/ref_counted.h"
#include "base/memory/weak_ptr.h"
#include "base/sequence_checker.h"
#include "base/threading/sequence_bound.h"
#include "services/device/usb/usb_device_handle.h"

#if BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_LINUX)
#include "base/containers/flat_set.h"
#endif  // BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_LINUX)

struct usbdevfs_urb;

namespace base {
class SequencedTaskRunner;
}

namespace device {

// Implementation of a USB device handle on top of the Linux USBFS ioctl
// interface available on Linux, Chrome OS and Android.
class UsbDeviceHandleUsbfs : public UsbDeviceHandle {
 public:
  class BlockingTaskRunnerHelper;

  // Constructs a new device handle from an existing |device| and open file
  // descriptor to that device. |blocking_task_runner| must run tasks on a
  // thread that supports FileDescriptorWatcher.
  UsbDeviceHandleUsbfs(
      scoped_refptr<UsbDevice> device,
      base::ScopedFD fd,
      base::ScopedFD lifeline_fd,
      const std::string& client_id,
      scoped_refptr<base::SequencedTaskRunner> blocking_task_runner);

  // Takes a pre-constructed BlockingTaskRunnerHelper,
  // it is used to inject a mock helper for testing
  UsbDeviceHandleUsbfs(
      scoped_refptr<UsbDevice> device,
      base::ScopedFD fd,
      base::ScopedFD lifeline_fd,
      const std::string& client_id,
      scoped_refptr<base::SequencedTaskRunner> blocking_task_runner,
      std::unique_ptr<BlockingTaskRunnerHelper> helper);

  // UsbDeviceHandle implementation.
  scoped_refptr<UsbDevice> GetDevice() const override;
  void Close() override;
  void SetConfiguration(int configuration_value,
                        ResultCallback callback) override;
  void ClaimInterface(int interface_number, ResultCallback callback) override;
  void ReleaseInterface(int interface_number, ResultCallback callback) override;
  void SetInterfaceAlternateSetting(int interface_number,
                                    int alternate_setting,
                                    ResultCallback callback) override;
  void ResetDevice(ResultCallback callback) override;
  void ClearHalt(mojom::UsbTransferDirection direction,
                 uint8_t endpoint_number,
                 ResultCallback callback) override;
  void ControlTransfer(mojom::UsbTransferDirection direction,
                       mojom::UsbControlTransferType request_type,
                       mojom::UsbControlTransferRecipient recipient,
                       uint8_t request,
                       uint16_t value,
                       uint16_t index,
                       scoped_refptr<base::RefCountedBytes> buffer,
                       unsigned int timeout,
                       TransferCallback callback) override;
  void IsochronousTransferIn(uint8_t endpoint_number,
                             const std::vector<uint32_t>& packet_lengths,
                             unsigned int timeout,
                             IsochronousTransferCallback callback) override;
  void IsochronousTransferOut(uint8_t endpoint_number,
                              scoped_refptr<base::RefCountedBytes> buffer,
                              const std::vector<uint32_t>& packet_lengths,
                              unsigned int timeout,
                              IsochronousTransferCallback callback) override;
  void GenericTransfer(mojom::UsbTransferDirection direction,
                       uint8_t endpoint_number,
                       scoped_refptr<base::RefCountedBytes> buffer,
                       unsigned int timeout,
                       TransferCallback callback) override;
  const mojom::UsbInterfaceInfo* FindInterfaceByEndpoint(
      uint8_t endpoint_address) override;

 protected:
  ~UsbDeviceHandleUsbfs() override;

  scoped_refptr<base::SequencedTaskRunner> task_runner() const {
    return task_runner_;
  }

#if BUILDFLAG(IS_ANDROID)
  // Releases ownership of |fd_| on the blocking task runner without closing it,
  // then resets |helper_|. Used only on Android where the file descriptor is
  // owned and closed by the Java UsbDeviceConnection object.
  void ReleaseFileDescriptor(base::OnceClosure callback);
#endif  // BUILDFLAG(IS_ANDROID)

  // Closes |fd_| and |lifeline_fd_| on the blocking task runner, then resets
  // |helper_|. Used on Linux and ChromeOS. Subclasses (such as
  // UsbDeviceHandleAndroid) override to call ReleaseFileDescriptor() instead.
  virtual void FinishClose();

  // Submits |urb| via USBDEVFS_SUBMITURB. Virtual for testing.
  virtual int SubmitUrb(usbdevfs_urb* urb);

 private:
  friend class MockBlockingTaskRunnerHelper;

  struct Transfer;
  struct InterfaceInfo {
    uint8_t alternate_setting;
  };
  struct EndpointInfo {
    mojom::UsbTransferType type;
    raw_ptr<const mojom::UsbInterfaceInfo> interface;
  };

  // Clears remaining |transfers_| after |helper_| has finished releasing or
  // closing |fd_| on the blocking task runner.
  void FinishCloseComplete();

  void SetConfigurationComplete(scoped_refptr<UsbDevice> device,
                                int configuration_value,
                                ResultCallback callback,
                                bool success);
  void SetAlternateInterfaceSettingComplete(int interface_number,
                                            int alternate_setting,
                                            ResultCallback callback,
                                            bool success);
  void DetachInterfaceComplete(int interface_number,
                               ResultCallback callback,
                               bool success);
  void ReleaseInterfaceComplete(int interface_number,
                                ResultCallback callback,
                                bool success);
  void ClaimInterfaceComplete(int interface_number,
                              ResultCallback callback,
                              bool success);
  void IsochronousTransferInternal(uint8_t endpoint_address,
                                   scoped_refptr<base::RefCountedBytes> buffer,
                                   size_t total_length,
                                   const std::vector<uint32_t>& packet_lengths,
                                   unsigned int timeout,
                                   IsochronousTransferCallback callback);
  void ReapedUrbs(const std::vector<usbdevfs_urb*>& urbs);
  void TransferComplete(std::unique_ptr<Transfer> transfer);
  void RefreshEndpointInfo();
  void ReportIsochronousError(
      const std::vector<uint32_t>& packet_lengths,
      UsbDeviceHandle::IsochronousTransferCallback callback,
      mojom::UsbTransferStatus status);
  void SetUpTimeoutCallback(Transfer* transfer, unsigned int timeout);
  void OnTimeout(Transfer* transfer);
  std::unique_ptr<Transfer> RemoveFromTransferList(Transfer* transfer);
  void CancelTransfer(Transfer* transfer, mojom::UsbTransferStatus status);
  void DiscardUrbBlocking(Transfer* transfer);
  void UrbDiscarded(Transfer* transfer);

  // Check if this interface claimed by this handler.
  bool IsInterfaceClaimedByThis(int interface_number) const;

  // Check if this interface claimed by any handler of this USB device.
  bool IsInterfaceClaimedByAny(int interface_number) const;

  scoped_refptr<UsbDevice> device_;
  int fd_;  // Copy of the base::ScopedFD held by |helper_|. Valid if |device_|.
  std::optional<std::string>
      client_id_;  // Client ID assigned by the Permission Broker.
  scoped_refptr<base::SequencedTaskRunner> task_runner_;

  // Maps claimed interfaces by interface number to their current alternate
  // setting.
  std::map<uint8_t, InterfaceInfo> interfaces_;

  // Maps endpoints (by endpoint address) to the interface they are a part of.
  // Only endpoints of currently claimed and selected interface alternates are
  // included in the map.
  std::map<uint8_t, EndpointInfo> endpoints_;

  // Helper object exists on the blocking task thread and all calls to it and
  // its destruction must be posted there.
  base::SequenceBound<std::unique_ptr<BlockingTaskRunnerHelper>> helper_;

  std::list<std::unique_ptr<Transfer>> transfers_;

  SEQUENCE_CHECKER(sequence_checker_);

  base::WeakPtrFactory<UsbDeviceHandleUsbfs> weak_factory_{this};
};

class UsbDeviceHandleUsbfs::BlockingTaskRunnerHelper {
 public:
  BlockingTaskRunnerHelper();

  BlockingTaskRunnerHelper(const BlockingTaskRunnerHelper&) = delete;
  BlockingTaskRunnerHelper& operator=(const BlockingTaskRunnerHelper&) = delete;

  virtual ~BlockingTaskRunnerHelper();

  virtual void Initialize(base::ScopedFD fd,
                          base::ScopedFD lifeline_fd,
                          base::WeakPtr<UsbDeviceHandleUsbfs> device_handle,
                          scoped_refptr<base::SequencedTaskRunner> task_runner);

#if BUILDFLAG(IS_ANDROID)
  // Stops watching and releases ownership of |fd_| without closing it.
  // Used only on Android where the file descriptor is owned and closed
  // by the Java UsbDeviceConnection object via JNI.
  void ReleaseFileDescriptor();
#endif  // BUILDFLAG(IS_ANDROID)

  // Stops watching and closes |fd_| and |lifeline_fd_|. Used on Linux and
  // ChromeOS where Chromium owns and must close the file descriptors.
  void CloseFileDescriptor();

  virtual bool SetConfiguration(int configuration_value);
  virtual bool ClaimInterface(int interface_number);
  virtual bool ReleaseInterface(int interface_number);
  virtual bool SetInterface(int interface_number, int alternate_setting);
  virtual bool ResetDevice();
  bool ClearHalt(uint8_t endpoint_address);
  virtual void DiscardUrb(Transfer* transfer);

#if BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_LINUX)
  // Detach the interface from a kernel driver before ClaimInterface
  virtual bool DetachInterface(int interface_number,
                               const CombinedInterfaceInfo& interfaceInfo,
                               bool allow_unrestricted_detach);

  // Reattach the interface to a kernel driver after ReleaseInterface
  virtual bool ReattachInterface(int interface_number);

  // Clears cached detached interface numbers after a configuration switch.
  virtual void ClearDetachedInterfaces();
#endif  // BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_LINUX)

 private:
  // Called when |fd_| is writable without blocking.
  void OnFileCanWriteWithoutBlocking();

#if BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_LINUX)
  // Called from |DetachInterface|.
  std::string GetKernelDriver(int interface_number) const;
#endif  // BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_LINUX)

  base::ScopedFD fd_;
  base::ScopedFD lifeline_fd_;
  base::WeakPtr<UsbDeviceHandleUsbfs> device_handle_;
  scoped_refptr<base::SequencedTaskRunner> task_runner_;
  std::unique_ptr<base::FileDescriptorWatcher::Controller> watch_controller_;
  SEQUENCE_CHECKER(sequence_checker_);

#if BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_LINUX)
  // All interfaces that have been detached from kernel drivers
  base::flat_set<int> detached_interfaces_;
#endif  // BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_LINUX)
};

}  // namespace device

#endif  // SERVICES_DEVICE_USB_USB_DEVICE_HANDLE_USBFS_H_
