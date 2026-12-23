// SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
#include "ThunderboltPower.h"
#include "common/Settings.h"

#include <IOKit/ps/IOPSKeys.h>
#include <IOKit/ps/IOPowerSources.h>

namespace deskflow::gui {
namespace {
bool onACPower()
{
  const auto snapshot = IOPSCopyPowerSourcesInfo();
  if (!snapshot)
    return false;
  const auto source = IOPSGetProvidingPowerSourceType(snapshot);
  const bool onAC = source && CFEqual(source, CFSTR(kIOPSACPowerValue));
  CFRelease(snapshot);
  return onAC;
}
} // namespace

ThunderboltPower::ThunderboltPower()
{
  connect(Settings::instance(), &Settings::settingsChanged, this, [this](const QString &key) {
    if (m_connected && (key == Settings::Mac::PreventIdleSleep || key == Settings::Mac::OnlyOnAC))
      updateSleep();
  });
}

ThunderboltPower::~ThunderboltPower()
{
  setCableConnected(false);
}

void ThunderboltPower::setCableConnected(bool connected)
{
  if (m_connected == connected)
    return;
  m_connected = connected;
  if (connected && Settings::value(Settings::Mac::WakeOnCable).toBool()) {
    const auto result =
        IOPMAssertionDeclareUserActivity(CFSTR("Deskflow Thunderbolt attached"), kIOPMUserActiveLocal, &m_activity);
    if (result != kIOReturnSuccess)
      qWarning("Unable to wake the display on Thunderbolt attachment (%d)", result);
  }
  if (!connected && m_activity != kIOPMNullAssertionID) {
    IOPMAssertionRelease(m_activity);
    m_activity = kIOPMNullAssertionID;
  }
  updateSleep();
}

void ThunderboltPower::observePower(bool enabled)
{
  if (enabled && !m_powerSource) {
    const auto changed = [](void *context) { static_cast<ThunderboltPower *>(context)->updateSleep(); };
    m_powerSource = IOPSCreateLimitedPowerNotification(changed, this);
    if (m_powerSource)
      CFRunLoopAddSource(CFRunLoopGetMain(), m_powerSource, kCFRunLoopCommonModes);
    else
      qWarning("Unable to monitor adapter changes, allowing idle sleep");
  } else if (!enabled && m_powerSource) {
    CFRunLoopRemoveSource(CFRunLoopGetMain(), m_powerSource, kCFRunLoopCommonModes);
    CFRelease(m_powerSource);
    m_powerSource = nullptr;
  }
}

void ThunderboltPower::updateSleep()
{
  const bool enabled = Settings::value(Settings::Mac::PreventIdleSleep).toBool();
  const bool onlyOnAC = Settings::value(Settings::Mac::OnlyOnAC).toBool();
  observePower(m_connected && enabled && onlyOnAC);
  const bool hold = shouldPreventSleep(m_connected, enabled, onlyOnAC, m_powerSource && onACPower());
  if (hold && m_idle == kIOPMNullAssertionID) {
    const auto result = IOPMAssertionCreateWithName(
        kIOPMAssertionTypePreventUserIdleSystemSleep, kIOPMAssertionLevelOn, CFSTR("Deskflow Thunderbolt link"), &m_idle
    );
    if (result != kIOReturnSuccess) {
      m_idle = kIOPMNullAssertionID;
      qWarning("Unable to prevent Thunderbolt idle sleep (%d)", result);
    }
  } else if (!hold && m_idle != kIOPMNullAssertionID) {
    IOPMAssertionRelease(m_idle);
    m_idle = kIOPMNullAssertionID;
  }
}

} // namespace deskflow::gui
