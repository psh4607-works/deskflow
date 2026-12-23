// SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
#pragma once

#include "NetworkMonitor.h"
#include "ThunderboltPower.h"
#include "common/DirectCable.h"
#include <QTimer>
#include <memory>

namespace deskflow::gui {

class ThunderboltLink : public QObject
{
  Q_OBJECT
public:
  struct Endpoint
  {
    QString address;
    quint16 port = 0;
    QString directAddress;
    int directIndex = 0;
    bool operator==(const Endpoint &) const = default;
  };

  explicit ThunderboltLink(QObject *parent = nullptr);
  ~ThunderboltLink() override;
  void start(bool server);
  void stop();
  bool active() const
  {
    return m_active;
  }
  Endpoint endpoint() const
  {
    return m_endpoint;
  }
  QString status() const
  {
    return m_status;
  }
  QString peer() const
  {
    return m_peer;
  }
  static QString scopedAddress(QHostAddress address);

Q_SIGNALS:
  void endpointChanged();
  void statusChanged();

protected:
  virtual DirectCable directCable() const
  {
    return DirectCable::find();
  }
  virtual bool hasRoute(int index, const QString &peer) const;
  void refresh();

private:
  class Discovery;
  void selectEndpoint();
  void failed(Discovery *source, int error);
  void update(Endpoint endpoint, const QString &status, const QString &peer = {});

  NetworkMonitor m_monitor;
  ThunderboltPower m_power;
  QTimer m_retry;
  std::unique_ptr<Discovery> m_discovery;
  std::unique_ptr<Discovery> m_direct;
  QString m_waitStatus;
  bool m_server = false;
  bool m_active = false;
  Endpoint m_endpoint;
  QString m_status;
  QString m_peer;
};
} // namespace deskflow::gui
