/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2015 - 2016 Synergy App Ltd
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "server/ClientProxy1_6.h"

#include "base/Log.h"
#include "deskflow/ClipboardChunk.h"
#include "deskflow/ProtocolUtil.h"
#include "deskflow/StreamChunker.h"
#include "io/IStream.h"
#include "server/Server.h"

//
// ClientProxy1_6
//

ClientProxy1_6::ClientProxy1_6(const std::string &name, deskflow::IStream *stream, Server *server, IEventQueue *events)
    : ClientProxy1_5(name, stream, server, events),
      m_events(events)
{
  m_events->addHandler(EventTypes::ClipboardSending, this, [this](const auto &e) {
    ClipboardChunk::send(getStream(), e.getDataObject());
  });
}

ClientProxy1_6::~ClientProxy1_6()
{
  m_events->removeHandler(EventTypes::ClipboardSending, this);
}

void ClientProxy1_6::setClipboard(ClipboardID id, const IClipboard *clipboard)
{
  // ignore if this clipboard is already clean
  if (m_clipboard[id].m_dirty) {
    // this clipboard is now clean
    m_clipboard[id].m_dirty = false;
    Clipboard::copy(&m_clipboard[id].m_clipboard, clipboard);

    std::string data = m_clipboard[id].m_clipboard.marshall();

    size_t size = data.size();
    LOG_DEBUG("sending clipboard %d to \"%s\"", id, getName().c_str());

    StreamChunker::sendClipboard(data, size, id, 0, m_events, this);
  }
}

void ClientProxy1_6::sendClipboardControl(ClipboardID id, uint32_t token, uint8_t mark, size_t bytes)
{
  if (supportsImmediateClipboard())
    m_events->addEvent(Event(EventTypes::ClipboardSending, this, ClipboardChunk::control(id, token, mark, bytes)));
}

void ClientProxy1_6::sendApprovedClipboard(ClipboardID id, uint32_t token, const std::string &data)
{
  if (supportsImmediateClipboard())
    StreamChunker::sendClipboard(data, data.size(), id, token, m_events, this);
}

bool ClientProxy1_6::recvClipboard()
{
  // parse message
  ClipboardID id;
  uint32_t seq;

  const auto approval = m_server->largeClipboardApproval(this);
  auto r = ClipboardChunk::assemble(
      getStream(), m_clipboardDataCached, id, seq, m_clipboardChunkState, m_server->getMaximumClipboardSizeBytes(),
      supportsImmediateClipboard(), approval.bytes ? &approval : nullptr
  );

  if (r == TransferState::Offered) {
    m_server->receiveClipboardOffer(this, id, seq, m_clipboardChunkState.offeredBytes);
    return true;
  }
  if (r == TransferState::Accepted || r == TransferState::Declined) {
    m_server->receiveClipboardDecision(this, id, seq, r == TransferState::Accepted);
    return true;
  }
  if (r == TransferState::Started) {
    size_t size = ClipboardChunk::getExpectedSize(m_clipboardChunkState);
    LOG_DEBUG("receiving clipboard %d size=%zu", id, size);
  } else if (r == TransferState::Finished) {
    LOG(
        (CLOG_DEBUG "received client \"%s\" clipboard %d seqnum=%d, size=%zu", getName().c_str(), id, seq,
         m_clipboardDataCached.size())
    );
    if (!IClipboard::validMarshalledData(m_clipboardDataCached)) {
      return false;
    }
    if (supportsImmediateClipboard() && (seq & kLargeClipboardTokenBit)) {
      m_server->receiveApprovedClipboard(this, id, seq, std::move(m_clipboardDataCached));
      m_clipboardDataCached.clear();
      return true;
    }
    // save clipboard
    m_clipboard[id].m_clipboard.unmarshall(m_clipboardDataCached, 0);
    m_clipboard[id].m_sequenceNumber = seq;
    m_clipboardDataCached.clear();
    m_clipboardDataCached.shrink_to_fit();

    if (supportsImmediateClipboard()) {
      m_server->receiveClipboardData(this, id, seq);
      return true;
    }
    // notify
    auto *info = new ClipboardInfo;
    info->m_id = id;
    info->m_sequenceNumber = seq;
    m_events->addEvent(Event(EventTypes::ClipboardChanged, getEventTarget(), info));
  } else if (r == TransferState::Error) {
    return false;
  }

  return true;
}
