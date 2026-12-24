/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "ServerProxyTests.h"

#include "base/Event.h"
#include "base/IEventQueue.h"
#include "client/Client.h"
#include "client/ServerProxy.h"
#include "common/Settings.h"
#include "deskflow/AppUtil.h"
#include "deskflow/ProtocolTypes.h"
#include "deskflow/ProtocolUtil.h"
#include "io/IStream.h"

#include <QTest>

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <deque>
#include <functional>
#include <map>
#include <string>
#include <vector>

namespace {

class TestAppUtil : public AppUtil
{
public:
  int run() override
  {
    return 0;
  }

  std::vector<std::string> getKeyboardLayoutList() override
  {
    return {"en"};
  }

  std::string getCurrentLanguageCode() override
  {
    return "en";
  }
};

class FakeStream : public deskflow::IStream
{
public:
  void push(const std::string &bytes)
  {
    m_chunks.push_back(bytes);
  }

  void close() override
  {
    m_chunks.clear();
    m_inputShutdown = true;
  }

  uint32_t read(void *buffer, uint32_t size) override
  {
    if (m_inputShutdown || m_chunks.empty() || size == 0) {
      return 0;
    }

    auto &front = m_chunks.front();
    const size_t bytesToRead = std::min(static_cast<size_t>(size), front.size());
    if (buffer != nullptr) {
      std::memcpy(buffer, front.data(), bytesToRead);
    }

    front.erase(0, bytesToRead);
    if (front.empty()) {
      m_chunks.pop_front();
    }
    return static_cast<uint32_t>(bytesToRead);
  }

  QByteArray output;
  void write(const void *bytes, uint32_t size) override
  {
    output.append(static_cast<const char *>(bytes), size);
  }

  void flush() override
  {
  }

  void shutdownInput() override
  {
    close();
  }

  void shutdownOutput() override
  {
  }

  void *getEventTarget() const override
  {
    return const_cast<FakeStream *>(this);
  }

  bool isReady() const override
  {
    return !m_inputShutdown && !m_chunks.empty();
  }

  uint32_t getSize() const override
  {
    size_t total = 0;
    for (const auto &chunk : m_chunks) {
      total += chunk.size();
    }
    return static_cast<uint32_t>(std::min<size_t>(total, UINT32_MAX));
  }

private:
  std::deque<std::string> m_chunks;
  bool m_inputShutdown = false;
};

class RecordingEventQueue : public IEventQueue
{
public:
  ~RecordingEventQueue() override
  {
    for (const auto &event : m_addedEvents) {
      Event::deleteData(event);
    }
  }

  int loop() override
  {
    return 0;
  }

  void adoptBuffer(IEventQueueBuffer *) override
  {
  }

  bool getEvent(Event &, double = -1.0) override
  {
    return false;
  }

  bool dispatchEvent(const Event &event) override
  {
    const auto handler = m_handlers.find(HandlerKey{event.getType(), event.getTarget()});
    if (handler == m_handlers.end()) {
      return false;
    }

    const auto callback = handler->second;
    callback(event);
    return true;
  }

  void addEvent(Event &&event) override
  {
    m_addedEvents.emplace_back(std::move(event));
  }

  EventQueueTimer *newTimer(double, void *) override
  {
    return timer();
  }

  EventQueueTimer *newOneShotTimer(double, void *) override
  {
    return timer();
  }

  void deleteTimer(EventQueueTimer *) override
  {
  }

  void addHandler(EventTypes type, void *target, const EventHandler &handler) override
  {
    m_handlers[HandlerKey{type, target}] = handler;
  }

  void removeHandler(EventTypes type, void *target) override
  {
    m_handlers.erase(HandlerKey{type, target});
  }

  void removeHandlers(void *target) override
  {
    for (auto it = m_handlers.begin(); it != m_handlers.end();) {
      if (it->first.target == target) {
        it = m_handlers.erase(it);
      } else {
        ++it;
      }
    }
  }

  void waitForReady() const override
  {
  }

  void *getSystemTarget() override
  {
    return this;
  }

  EventQueueTimer *timer()
  {
    return reinterpret_cast<EventQueueTimer *>(&m_timerStorage);
  }

  const std::vector<Event> &addedEvents() const
  {
    return m_addedEvents;
  }

private:
  struct HandlerKey
  {
    EventTypes type;
    void *target;

    bool operator<(const HandlerKey &other) const
    {
      if (type != other.type) {
        return static_cast<uint32_t>(type) < static_cast<uint32_t>(other.type);
      }
      return std::less<void *>{}(target, other.target);
    }
  };

  int m_timerStorage = 0;
  std::map<HandlerKey, EventHandler> m_handlers;
  std::vector<Event> m_addedEvents;
};

class TestServerProxy : public ServerProxy
{
public:
  using ServerProxy::sendInfo;
  using ServerProxy::ServerProxy;

  bool parseHandshakeMessageReturnsDisconnect(const uint8_t *code)
  {
    return parseHandshakeMessage(code) == ConnectionResult::Disconnect;
  }
};

Client *undereferenceableClient()
{
  // These paths must queue cleanup without calling through to Client.
  return reinterpret_cast<Client *>(0x1);
}

TestAppUtil &testAppUtil()
{
  static TestAppUtil util;
  return util;
}

const Client::DisconnectRequest *disconnectRequest(const RecordingEventQueue &events)
{
  if (events.addedEvents().size() != 1) {
    return nullptr;
  }
  return static_cast<const Client::DisconnectRequest *>(events.addedEvents().front().getDataObject());
}

} // namespace

void ServerProxyTests::initTestCase()
{
  (void)testAppUtil();
  m_log.setFilter(LogLevel::Level::Debug);
}

#ifdef Q_OS_MACOS
namespace {
struct SwipeFixture
{
  using Phase = deskflow::mac::SwipePhase;
  RecordingEventQueue events;
  deskflow::mac::SwipeSession::Clock::time_point now{};
  std::vector<Phase> posted;
  QByteArray reason;
  bool failEnd = false;
  deskflow::mac::SwipeSession session{
      events, [this](const char *message) { reason = message; },
      [this](Phase phase, double) {
        posted.push_back(phase);
        return !(failEnd && phase == Phase::End);
      },
      [this] { return now; }
  };

  bool fireTimer()
  {
    return events.dispatchEvent(Event(EventTypes::Timer, events.timer()));
  }
};
} // namespace

void ServerProxyTests::swipeTimeoutAndRecovery()
{
  using enum deskflow::mac::SwipePhase;
  SwipeFixture f;
  f.session.play({Begin, -2500});
  for (int second = 1; second <= 12; ++second) {
    f.now += std::chrono::seconds(1);
    f.session.play({Change, -2500});
    if (second % 5 == 0)
      QVERIFY(f.fireTimer());
  }
  QCOMPARE(f.posted.size(), 2u);
  f.now += std::chrono::seconds(5);
  QVERIFY(f.fireTimer());
  QCOMPARE(f.reason, "swipe-timeout");
  QCOMPARE(f.posted.back(), Cancel);
  QVERIFY(!f.fireTimer());
  f.session.play({Change, -7000});
  f.session.play({End, -10000});
  QCOMPARE(f.posted.size(), 3u);
  f.session.play({Begin, 5000});
  f.session.play({End, 10000});
  QCOMPARE(f.posted.back(), End);
  QVERIFY(!f.fireTimer());
}

void ServerProxyTests::swipeCleanupIsIdempotent()
{
  using enum deskflow::mac::SwipePhase;
  SwipeFixture f;
  f.session.play({Begin, 2000});
  f.session.play({Begin, -2000});
  QCOMPARE(f.posted.size(), 5u);
  QCOMPARE(f.posted.at(2), Cancel);
  f.session.cancel("swipe-leave");
  f.session.cancel("swipe-disconnect");
  QCOMPARE(f.reason, "swipe-leave");
  QCOMPARE(f.posted.size(), 6u);
  QVERIFY(!f.fireTimer());
  {
    deskflow::mac::SwipeSession next{
        f.events, [&f](const char *message) { f.reason = message; },
        [&f](auto phase, double) {
          f.posted.push_back(phase);
          return true;
        }
    };
    next.play({Begin, 2500});
  }
  QCOMPARE(f.posted.back(), Cancel);
  QCOMPARE(f.reason, "swipe-disconnect");
  QVERIFY(!f.fireTimer());
}

void ServerProxyTests::swipeRejectsLateAndInvalidEvents()
{
  using enum deskflow::mac::SwipePhase;
  SwipeFixture f;
  f.session.play({Begin, 2000});
  f.now += std::chrono::seconds(6);
  f.session.play({End, 10000});
  QCOMPARE(f.reason, "swipe-timeout");
  f.session.play({Begin, 2000});
  f.session.play({Change, 20000});
  QCOMPARE(f.reason, "swipe-invalid");
  f.failEnd = true;
  f.session.play({Begin, 2000});
  f.session.play({End, 10000});
  QCOMPARE(f.reason, "swipe-end-failed");
  QCOMPARE(f.posted.back(), Cancel);
  QVERIFY(!f.fireTimer());
}

void ServerProxyTests::signedSwipeProgress()
{
  using namespace deskflow::mac;
  FakeStream stream;
  ProtocolUtil::writef(&stream, swipeMessage, static_cast<int>(SwipePhase::Change), -2500);
  QCOMPARE(stream.output, "DSWP" + QByteArray::fromHex("02 f63c"));
  stream.push(stream.output.mid(4).toStdString());
  uint8_t phase = 0;
  int16_t progress = 0;
  QVERIFY(ProtocolUtil::readf(&stream, swipeMessage + 4, &phase, &progress));
  QCOMPARE(phase, 2);
  QCOMPARE(progress, -2500);
}

void ServerProxyTests::sendSwipeInfo()
{
  RecordingEventQueue events;
  FakeStream stream;
  TestServerProxy proxy(undereferenceableClient(), &stream, &events);
  ClientInfo info{};
  info.m_w = 1920;
  info.m_h = 1080;
  info.m_mx = 400;
  info.m_my = 300;
  proxy.sendInfo(info);
  QCOMPARE(stream.output.size(), 18);
  QCOMPARE(stream.output.left(12), "DINF" + QByteArray::fromHex("0000 0000 0780 0438"));
  QCOMPARE(stream.output.right(4), QByteArray::fromHex("0190 012c"));
  const auto tag = stream.output.mid(12, 2).toHex().left(3);
  const auto expected = deskflow::mac::SwipePlayer::supported() ? "53b" : "53a";
  QCOMPARE(tag, Settings::personalBuild() ? expected : "000");
}
#endif

void ServerProxyTests::handleKeepAliveAlarm_timeout_queuesDisconnectRequest()
{
  RecordingEventQueue events;
  FakeStream stream;
  ServerProxy proxy(undereferenceableClient(), &stream, &events);

  QVERIFY(events.dispatchEvent(Event(EventTypes::Timer, events.timer())));

  QCOMPARE(events.addedEvents().size(), static_cast<size_t>(1));
  const auto &event = events.addedEvents().front();
  QVERIFY(event.getType() == EventTypes::ClientDisconnectRequested);
  QCOMPARE(event.getTarget(), stream.getEventTarget());

  const auto *request = disconnectRequest(events);
  QVERIFY(request != nullptr);
  QVERIFY(request->kind() == Client::DisconnectRequest::Kind::Disconnect);
  QCOMPARE(QString::fromUtf8(request->message()), QStringLiteral("server is not responding"));
}

void ServerProxyTests::handleData_incompleteMessage_queuesDisconnectRequest()
{
  RecordingEventQueue events;
  FakeStream stream;
  stream.push("DF");
  ServerProxy proxy(undereferenceableClient(), &stream, &events);

  QVERIFY(events.dispatchEvent(Event(EventTypes::StreamInputReady, stream.getEventTarget())));

  QCOMPARE(events.addedEvents().size(), static_cast<size_t>(1));
  const auto &event = events.addedEvents().front();
  QVERIFY(event.getType() == EventTypes::ClientDisconnectRequested);
  QCOMPARE(event.getTarget(), stream.getEventTarget());

  const auto *request = disconnectRequest(events);
  QVERIFY(request != nullptr);
  QVERIFY(request->kind() == Client::DisconnectRequest::Kind::Disconnect);
  QCOMPARE(QString::fromUtf8(request->message()), QStringLiteral("incomplete message from server"));
}

void ServerProxyTests::parseHandshakeMessage_protocolError_queuesRefusalRequest()
{
  RecordingEventQueue events;
  FakeStream stream;
  TestServerProxy proxy(undereferenceableClient(), &stream, &events);

  QVERIFY(proxy.parseHandshakeMessageReturnsDisconnect(reinterpret_cast<const uint8_t *>(kMsgEBad)));
  QCOMPARE(events.addedEvents().size(), static_cast<size_t>(1));
  const auto *request = disconnectRequest(events);
  QVERIFY(request != nullptr);
  QVERIFY(request->kind() == Client::DisconnectRequest::Kind::Refuse);
  QVERIFY(request->refusalReason() == deskflow::core::ConnectionRefusal::ProtocolError);
  QCOMPARE(QString::fromUtf8(request->message()), QStringLiteral("server reported a protocol error"));
}

QTEST_MAIN(ServerProxyTests)
