/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */
#pragma once
#include <QString>
#include <atomic>
#include <cstddef>
#include <memory>

namespace deskflow {
struct ClipboardConsent
{
  // 0 pending, 1 accept, -1 decline. Only the first local decision applies.
  std::atomic<int> decision{0};
};
std::shared_ptr<ClipboardConsent> requestClipboardConsent(size_t bytes);
void resolveClipboardConsent(const QString &token, bool accepted);
} // namespace deskflow
