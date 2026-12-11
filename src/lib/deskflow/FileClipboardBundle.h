/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */
#pragma once

#include <QByteArray>
#include <QStringList>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace deskflow::fileclipboard {

// This is an implementation ceiling, separate from the automatic-sync limit.
// The existing in-memory clipboard transport cannot safely buffer unlimited files.
inline constexpr size_t kMaxBundleBytes = 128 * 1024 * 1024;
inline constexpr size_t kMaxFiles = 256;

// Pack actual bytes of regular local files. Never send source paths or follow links.
std::string pack(const QStringList &paths);
bool valid(std::string_view bundle);
// Restore into a private temporary directory. Returns no paths on any failure.
QStringList materialize(std::string_view bundle);
QStringList pathsFromUris(const QByteArray &uriList);
QByteArray urisFromPaths(const QStringList &paths);

} // namespace deskflow::fileclipboard
