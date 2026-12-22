// SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception

#pragma once

#include <CoreGraphics/CoreGraphics.h>
#include <QDateTime>
#include <QDir>
#include <chrono>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>

namespace deskflow::mac {

class CursorMotion
{
public:
  void begin(CGPoint point)
  {
    m_anchor = point;
  }
  void end()
  {
    m_anchor.reset();
  }
  bool active() const
  {
    return m_anchor.has_value();
  }

  bool changed(CGPoint point)
  {
    if (!m_anchor || CGPointEqualToPoint(*m_anchor, point))
      return false;
    end();
    return true;
  }

private:
  std::optional<CGPoint> m_anchor;
};

class CursorLog
{
public:
  explicit CursorLog(const QString &path) : m_dir(path)
  {
  }
  bool append(const QDateTime &time, const QByteArray &message);

private:
  QDir m_dir;
  QDate m_day;
};

class CursorDiagnostics
{
public:
  explicit CursorDiagnostics(bool primary);
  using PositionReader = std::function<std::optional<CGPoint>()>;
  CursorDiagnostics(bool primary, const QString &path, PositionReader position);
  ~CursorDiagnostics();
  void record(const char *event, std::optional<int> result = {}) const;
  void beginRemote();
  void onMotion();
  void endRemote();

private:
  const bool m_primary;
  std::unique_ptr<CursorLog> m_log;
  const PositionReader m_position;
  std::mutex m_mutex;
  CursorMotion m_motion;
  std::chrono::steady_clock::time_point m_nextSample{};
};

} // namespace deskflow::mac
