// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef ASH_WEBUI_PRINT_MANAGEMENT_BACKEND_PRINT_MANAGEMENT_HANDLER_H_
#define ASH_WEBUI_PRINT_MANAGEMENT_BACKEND_PRINT_MANAGEMENT_HANDLER_H_

#include "base/memory/raw_ref.h"
#include "chromeos/components/print_management/mojom/printing_manager.mojom.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/receiver.h"

namespace user_manager {
class User;
}  // namespace user_manager

namespace ash::printing::printing_manager {

class PrintManagementHandler : public chromeos::printing::printing_manager::
                                   mojom::PrintManagementHandler {
 public:
  // `user` must be non-null and must outlive `this`.
  explicit PrintManagementHandler(const user_manager::User* user);
  PrintManagementHandler(const PrintManagementHandler&) = delete;
  PrintManagementHandler& operator=(const PrintManagementHandler&) = delete;
  ~PrintManagementHandler() override;

  // PrintManagementHandler:
  void LaunchPrinterSettings(
      chromeos::printing::printing_manager::mojom::LaunchSource source)
      override;
  void RecordGetPrintJobsRequestDuration(uint32_t duration) override;

  void BindInterface(
      mojo::PendingReceiver<
          chromeos::printing::printing_manager::mojom::PrintManagementHandler>
          receiver);

 private:
  const raw_ref<const user_manager::User> user_;
  mojo::Receiver<
      chromeos::printing::printing_manager::mojom::PrintManagementHandler>
      receiver_{this};
};

}  // namespace ash::printing::printing_manager

#endif  // ASH_WEBUI_PRINT_MANAGEMENT_BACKEND_PRINT_MANAGEMENT_HANDLER_H_
