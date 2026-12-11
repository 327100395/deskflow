/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2015 - 2016 Synergy App Ltd
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#pragma once

#include "deskflow/Chunk.h"
#include "deskflow/ClipboardTypes.h"
#include "deskflow/ProtocolTypes.h"

#include <cstddef>
#include <string>

constexpr static auto s_clipboardChunkMetaSize = 7;

namespace deskflow {
class IStream;
}

// Large offers use a separate sequence namespace from ordinary clipboard data.
inline constexpr uint32_t kLargeClipboardTokenBit = 0x80000000u;
inline constexpr size_t kMaximumLargeClipboardBytes = 128 * 1024 * 1024 + 4096;

struct ClipboardReceiveApproval
{
  ClipboardID id = 0;
  uint32_t token = 0;
  size_t bytes = 0;
};

struct ClipboardChunkAssemblyState
{
  size_t expectedSize = 0;
  bool active = false;
  unsigned int progressPercent = 0;
  ClipboardID id = 0;
  uint32_t sequence = 0;
  bool discarding = false;
  size_t offeredBytes = 0;
};

class ClipboardChunk : public Chunk
{
public:
  explicit ClipboardChunk(size_t size);

  static ClipboardChunk *start(ClipboardID id, uint32_t sequence, const std::string &size);
  static ClipboardChunk *data(ClipboardID id, uint32_t sequence, const std::string &data);
  static ClipboardChunk *end(ClipboardID id, uint32_t sequence);

  static TransferState assemble(
      deskflow::IStream *stream, std::string &dataCached, ClipboardID &id, uint32_t &sequence,
      ClipboardChunkAssemblyState &state, size_t maxDataSize, bool supportsOffers = false,
      const ClipboardReceiveApproval *approval = nullptr
  );

  static void send(deskflow::IStream *stream, void *data);
  static ClipboardChunk *control(ClipboardID id, uint32_t token, uint8_t mark, size_t bytes = 0);

  static size_t getExpectedSize(const ClipboardChunkAssemblyState &state)
  {
    return state.expectedSize;
  }
};
