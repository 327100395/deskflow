/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */
#include "deskflow/ClipboardConsent.h"
#include "deskflow/ipc/CoreIpc.h"
#include <QHash>
#include <QUuid>
#include <mutex>

namespace deskflow {
namespace {
std::mutex mutex;
QHash<QString, std::weak_ptr<ClipboardConsent>> requests;
} // namespace
std::shared_ptr<ClipboardConsent> requestClipboardConsent(size_t bytes)
{
  const auto token = QUuid::createUuid().toString(QUuid::WithoutBraces);
  auto result = std::make_shared<ClipboardConsent>();
  {
    std::scoped_lock lock(mutex);
    for (auto it = requests.begin(); it != requests.end();) {
      if (it.value().expired())
        it = requests.erase(it);
      else
        ++it;
    }
    requests.insert(token, result);
  }
  ipcSendToClient("clipboardOffer", token + "," + QString::number(static_cast<qulonglong>(bytes)));
  return result;
}
void resolveClipboardConsent(const QString &token, bool accepted)
{
  std::scoped_lock lock(mutex);
  auto it = requests.find(token);
  if (it == requests.end())
    return;
  if (auto request = it.value().lock()) {
    int pending = 0;
    request->decision.compare_exchange_strong(pending, accepted ? 1 : -1);
  }
  requests.erase(it);
}
} // namespace deskflow
