/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2015 - 2016 Synergy App Ltd
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "deskflow/ClipboardChunk.h"

#include "base/Log.h"
#include "deskflow/ProtocolTypes.h"
#include "deskflow/ProtocolUtil.h"
#include "io/IStream.h"
#include <algorithm>
#include <cstring>
#include <limits>

namespace {

void clearCachedData(std::string &dataCached)
{
  dataCached.clear();
  dataCached.shrink_to_fit();
}

bool wouldExceed(size_t currentSize, size_t extraSize, size_t limit)
{
  return currentSize > limit || extraSize > limit - currentSize;
}

} // namespace

ClipboardChunk::ClipboardChunk(size_t size) : Chunk(size)
{
  m_dataSize = size - s_clipboardChunkMetaSize;
}

ClipboardChunk *ClipboardChunk::start(ClipboardID id, uint32_t sequence, const std::string &size)
{
  size_t sizeLength = size.size();
  auto *start = new ClipboardChunk(sizeLength + s_clipboardChunkMetaSize);
  char *chunk = start->m_chunk;

  chunk[0] = id;
  std::memcpy(&chunk[1], &sequence, 4);
  chunk[5] = ChunkType::DataStart;
  memcpy(&chunk[6], size.c_str(), sizeLength);
  chunk[sizeLength + s_clipboardChunkMetaSize - 1] = '\0';

  return start;
}

ClipboardChunk *ClipboardChunk::data(ClipboardID id, uint32_t sequence, const std::string &data)
{
  size_t dataSize = data.size();
  auto *chunk = new ClipboardChunk(dataSize + s_clipboardChunkMetaSize);
  char *chunkData = chunk->m_chunk;

  chunkData[0] = id;
  std::memcpy(&chunkData[1], &sequence, 4);
  chunkData[5] = ChunkType::DataChunk;
  memcpy(&chunkData[6], data.c_str(), dataSize);
  chunkData[dataSize + s_clipboardChunkMetaSize - 1] = '\0';

  return chunk;
}

ClipboardChunk *ClipboardChunk::end(ClipboardID id, uint32_t sequence)
{
  auto *end = new ClipboardChunk(s_clipboardChunkMetaSize);
  char *chunk = end->m_chunk;

  chunk[0] = id;
  std::memcpy(&chunk[1], &sequence, 4);
  chunk[5] = ChunkType::DataEnd;
  chunk[s_clipboardChunkMetaSize - 1] = '\0';
  return end;
}

TransferState ClipboardChunk::assemble(
    deskflow::IStream *stream, std::string &dataCached, ClipboardID &id, uint32_t &sequence,
    ClipboardChunkAssemblyState &state, size_t maxDataSize, bool supportsOffers,
    const ClipboardReceiveApproval *approval
)
{
  using enum TransferState;
  uint8_t mark;
  std::string data;
  auto reset = [&]() {
    state = {};
    clearCachedData(dataCached);
  };
  auto isOversize = [&]() { return state.discarding; };

  if (!ProtocolUtil::readf(stream, kMsgDClipboard + 4, &id, &sequence, &mark, &data)) {
    reset();
    return Error;
  }

  if (id >= kClipboardEnd) {
    LOG_ERR("clipboard chunk invalid id: %d", id);
    reset();
    return Error;
  }

  if (supportsOffers &&
      (mark == ChunkType::DataOffer || mark == ChunkType::DataAccept || mark == ChunkType::DataDecline)) {
    if (!(sequence & kLargeClipboardTokenBit))
      return Error;
    if (mark == ChunkType::DataOffer) {
      bool ok = false;
      const auto bytes = QString::fromStdString(data).toULongLong(&ok);
      if (!ok || bytes == 0 || bytes > kMaximumLargeClipboardBytes)
        return Error;
      state.offeredBytes = static_cast<size_t>(bytes);
      return Offered;
    }
    if (!data.empty())
      return Error;
    return mark == ChunkType::DataAccept ? Accepted : Declined;
  }

  if (mark == ChunkType::DataStart) {
    bool ok = false;
    const auto expected = QString::fromStdString(data).toULongLong(&ok);
    if (!ok || expected > std::numeric_limits<size_t>::max()) {
      LOG_ERR("clipboard invalid size header: %s", data.c_str());
      reset();
      return Error;
    }

    clearCachedData(dataCached);
    state.expectedSize = static_cast<size_t>(expected);
    state.active = true;
    state.progressPercent = 0;
    state.id = id;
    state.sequence = sequence;
    const bool large = supportsOffers && (sequence & kLargeClipboardTokenBit);
    const bool approved = approval && approval->id == id && approval->token == sequence &&
                          approval->bytes == state.expectedSize && state.expectedSize <= kMaximumLargeClipboardBytes;
    state.discarding = large ? !approved : state.expectedSize > maxDataSize;

    if (isOversize()) {
      LOG_WARN("not receiving clipboard data, exceeds limit, size: %zu, limit: %zu", state.expectedSize, maxDataSize);
      return Oversize;
    }

    if (state.expectedSize >= 512 * 1024 || (supportsOffers && (sequence & kLargeClipboardTokenBit))) {
      LOG_INFO("clipboard receive progress: 0%% (0/%zu bytes)", state.expectedSize);
    }
    LOG_DEBUG("start receiving clipboard data, expected size=%zu", state.expectedSize);
    return Started;
  } else if (mark == ChunkType::DataChunk) {
    if (!state.active || state.id != id || state.sequence != sequence) {
      LOG_ERR("clipboard data chunk has no matching start");
      reset();
      return Error;
    }

    // sender keeps streaming after an oversize start; drop silently, already logged at start
    if (isOversize() || maxDataSize == 0) {
      state.discarding = true;
      return Oversize;
    }

    if (wouldExceed(dataCached.size(), data.size(), state.expectedSize)) {
      LOG_ERR(
          "clipboard size exceeds declared, size: %zu, declared: %zu", dataCached.size() + data.size(),
          state.expectedSize
      );
      reset();
      return Error;
    }

    dataCached.append(data);
    if (state.expectedSize != 0) {
      // Use floating-point division to avoid overflowing when calculating percent.
      // Reserve 100% for the successfully validated end marker.
      const auto percent = static_cast<unsigned int>(std::min(
          99.0L, 100.0L * static_cast<long double>(dataCached.size()) / static_cast<long double>(state.expectedSize)
      ));
      if ((state.expectedSize >= 512 * 1024 || (supportsOffers && (sequence & kLargeClipboardTokenBit))) &&
          percent / 10 > state.progressPercent / 10) {
        LOG_INFO("clipboard receive progress: %u%% (%zu/%zu bytes)", percent, dataCached.size(), state.expectedSize);
      }
      state.progressPercent = percent;
    }
    return TransferState::InProgress;
  } else if (mark == ChunkType::DataEnd) {
    if (!state.active || state.id != id || state.sequence != sequence) {
      LOG_ERR("clipboard end chunk has no matching start");
      reset();
      return Error;
    }

    // end of an oversize transfer: nothing was cached, so skip the size check; already logged at start
    if (isOversize()) {
      reset();
      return Oversize;
    }

    state.active = false;

    if (state.expectedSize != dataCached.size()) {
      LOG_ERR("corrupted clipboard data, expected size=%zu actual size=%zu", state.expectedSize, dataCached.size());
      reset();
      return Error;
    }
    state.progressPercent = 100;
    if (state.expectedSize >= 512 * 1024 || (supportsOffers && (sequence & kLargeClipboardTokenBit))) {
      LOG_INFO("clipboard receive progress: 100%% (%zu/%zu bytes)", dataCached.size(), state.expectedSize);
    }
    return Finished;
  }

  LOG_ERR("unknown clipboard chunk mark");
  reset();
  return Error;
}

ClipboardChunk *ClipboardChunk::control(ClipboardID id, uint32_t token, uint8_t mark, size_t bytes)
{
  std::string content;
  if (mark == ChunkType::DataOffer)
    content = std::to_string(bytes);
  auto *chunk = start(id, token, content);
  chunk->m_chunk[5] = mark;
  return chunk;
}

void ClipboardChunk::send(deskflow::IStream *stream, void *data)
{
  const auto *clipboardData = static_cast<ClipboardChunk *>(data);

  LOG_VERBOSE("sending clipboard chunk");

  const char *chunk = clipboardData->m_chunk;
  ClipboardID id = chunk[0];
  uint32_t sequence;
  std::memcpy(&sequence, &chunk[1], 4);
  uint8_t mark = chunk[5];
  std::string dataChunk(&chunk[6], clipboardData->m_dataSize);

  switch (mark) {
  case ChunkType::DataStart:
    LOG_VERBOSE("sending clipboard chunk start: size=%s", dataChunk.c_str());
    break;

  case ChunkType::DataChunk:
    LOG_VERBOSE("sending clipboard chunk data: size=%i", dataChunk.size());
    break;

  case ChunkType::DataEnd:
    LOG_VERBOSE("sending clipboard finished");
    break;

  default:
    break;
  }

  ProtocolUtil::writef(stream, kMsgDClipboard, id, sequence, mark, &dataChunk);
}
