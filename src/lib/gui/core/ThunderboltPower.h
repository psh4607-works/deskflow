// SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
#pragma once

#include <IOKit/pwr_mgt/IOPMLib.h>
#include <QObject>

namespace deskflow::gui {

class ThunderboltPower final : public QObject
{
public:
  ThunderboltPower();
  ~ThunderboltPower() override;

  void setCableConnected(bool connected);
  static bool shouldPreventSleep(bool connected, bool enabled, bool onlyOnAC, bool onAC)
  {
    return connected && enabled && (!onlyOnAC || onAC);
  }

private:
  void updateSleep();
  void observePower(bool enabled);

  bool m_connected = false;
  CFRunLoopSourceRef m_powerSource = nullptr;
  IOPMAssertionID m_idle = kIOPMNullAssertionID;
  IOPMAssertionID m_activity = kIOPMNullAssertionID;
};

} // namespace deskflow::gui
