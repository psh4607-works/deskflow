// SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception

#include "platform/OSXCursorDiagnostics.h"

#include <QFile>
#include <dispatch/dispatch.h>

namespace deskflow::mac {

bool CursorLog::append(const QDateTime &time, const QByteArray &message)
{
  const auto day = time.date();
  if (m_day != day) {
    if (!m_dir.mkpath("."))
      return false;
    for (const auto &name : m_dir.entryList({"cursor-*.log"}, QDir::Files | QDir::NoSymLinks)) {
      if (name.size() != 21)
        continue;
      const auto date = QDate::fromString(name.mid(7, 10), Qt::ISODate);
      if (date.isValid() && date < day.addDays(-13))
        m_dir.remove(name);
    }
    m_day = day;
  }

  QFile file(m_dir.filePath("cursor-" + day.toString(Qt::ISODate) + ".log"));
  const auto line = time.toString(Qt::ISODateWithMs).toUtf8() + ' ' + message + '\n';
  constexpr qint64 dailyLimit = 7'000'000;
  if (file.size() + line.size() > dailyLimit ||
      !file.open(QIODevice::WriteOnly | QIODevice::Append, QFileDevice::ReadOwner | QFileDevice::WriteOwner))
    return false;
  return file.write(line) == line.size() && file.flush();
}

static dispatch_queue_t cursorQueue()
{
  static auto queue = dispatch_queue_create("deskflow.cursor-log", DISPATCH_QUEUE_SERIAL);
  return queue;
}

static std::optional<CGPoint> livePosition()
{
  // Event coordinates can be queued or synthetic. Read the current system pointer.
  auto event = CGEventCreate(nullptr);
  if (!event)
    return {};
  const auto point = CGEventGetLocation(event);
  CFRelease(event);
  return point;
}

CursorDiagnostics::CursorDiagnostics(bool primary) : m_primary(primary), m_position(livePosition)
{
#ifdef MAC_PERSONAL_BUILD
  m_log = std::make_unique<CursorLog>(QDir::homePath() + "/Library/Logs/DeskflowPersonal");
#endif
}

CursorDiagnostics::CursorDiagnostics(bool primary, const QString &path, PositionReader position)
    : m_primary(primary),
      m_log(std::make_unique<CursorLog>(path)),
      m_position(std::move(position))
{
}

CursorDiagnostics::~CursorDiagnostics()
{
  // Drain pending appends before releasing the log.
  if (m_log)
    dispatch_sync(cursorQueue(), ^{});
}

void CursorDiagnostics::record(const char *event, std::optional<int> result) const
{
  auto *log = m_log.get();
  if (!log)
    return;
  const auto time = QDateTime::currentDateTimeUtc();
  auto message = QByteArray(m_primary ? "server " : "client ") + event;
  if (result)
    message += " result=" + QByteArray::number(*result);

  // Never perform file I/O on the Quartz event tap thread.
  dispatch_async(cursorQueue(), ^{
    static bool failed = false;
    if (log->append(time, message))
      failed = false;
    else if (!failed) {
      failed = true;
      qWarning("Unable to append Deskflow cursor diagnostics");
    }
  });
}

void CursorDiagnostics::beginRemote()
{
  if (!m_log)
    return;
  std::lock_guard lock(m_mutex);
  m_motion.end();
  if (auto point = m_position())
    m_motion.begin(*point);
  else
    record("anchor-unavailable");
  m_nextSample = {};
}

void CursorDiagnostics::onMotion()
{
  if (!m_log)
    return;
  // Only sample on incoming motion, at most ten times per second.
  std::unique_lock lock(m_mutex, std::try_to_lock);
  if (!lock || !m_motion.active())
    return;
  const auto now = std::chrono::steady_clock::now();
  if (now < m_nextSample)
    return;
  m_nextSample = now + std::chrono::milliseconds(100);
  if (auto point = m_position(); point && m_motion.changed(*point))
    record("local-pointer-moved");
}

void CursorDiagnostics::endRemote()
{
  if (!m_log)
    return;
  std::lock_guard lock(m_mutex);
  if (m_motion.active()) {
    if (auto point = m_position(); point && m_motion.changed(*point))
      record("local-pointer-moved");
    m_motion.end();
  }
}

} // namespace deskflow::mac
