/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2025-2026 Synergy App Ltd
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "CoreIpcServer.h"

#include "base/Log.h"
#include "deskflow/ClipboardConsent.h"
#ifdef Q_OS_WIN
#include <windows.h>
#else
#include <sys/socket.h>
#include <unistd.h>
#endif
#include "common/Constants.h"

#include <QLocalSocket>

namespace deskflow::core::ipc {

static CoreIpcServer *s_instance = nullptr;

// Clipboard approval must originate from the interactive local user's session,
// not simply from any client able to connect to the general-purpose IPC socket.
static bool isLocalConsentPeer(QLocalSocket *socket)
{
#ifdef Q_OS_WIN
  ULONG pid = 0;
  DWORD peerSession = 0, coreSession = 0;
  return GetNamedPipeClientProcessId(reinterpret_cast<HANDLE>(socket->socketDescriptor()), &pid) &&
         ProcessIdToSessionId(pid, &peerSession) && ProcessIdToSessionId(GetCurrentProcessId(), &coreSession) &&
         peerSession != 0 && peerSession == coreSession;
#elif defined(Q_OS_LINUX)
  struct ucred credentials{};
  socklen_t length = sizeof(credentials);
  return getsockopt(static_cast<int>(socket->socketDescriptor()), SOL_SOCKET, SO_PEERCRED, &credentials, &length) ==
             0 &&
         credentials.uid == geteuid();
#elif defined(Q_OS_MACOS) || defined(Q_OS_FREEBSD)
  uid_t uid;
  gid_t gid;
  return getpeereid(static_cast<int>(socket->socketDescriptor()), &uid, &gid) == 0 && uid == geteuid();
#else
  return false;
#endif
}

CoreIpcServer::CoreIpcServer(QObject *parent) : IpcServer(parent, kCoreIpcName, QStringLiteral("core"))
{
  assert(s_instance == nullptr);
  s_instance = this;
}

CoreIpcServer &CoreIpcServer::instance()
{
  assert(s_instance != nullptr);
  return *s_instance;
}

void CoreIpcServer::processCommand(QLocalSocket *clientSocket, const QString &command, const QStringList &parts)
{
  if (command == QStringLiteral("clipboardDecision")) {
    if (parts.size() == 2 && isLocalConsentPeer(clientSocket)) {
      const auto args = parts.at(1).split(',');
      if (args.size() == 2 && (args.at(1) == "yes" || args.at(1) == "no"))
        deskflow::resolveClipboardConsent(args.at(0), args.at(1) == "yes");
    }
    return;
  }
  if (command == QStringLiteral("stop")) {
    LOG_DEBUG("core ipc server got stop message");
    writeToClientSocket(clientSocket, QStringLiteral("ok"));
    broadcastCommand(QStringLiteral("bye"));
    Q_EMIT stopProcessRequested();
    return;
  }
  LOG_WARN("core ipc server got unknown command: %s", command.toUtf8().constData());
}

} // namespace deskflow::core::ipc
