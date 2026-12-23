// SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
#pragma once

#include <IOKit/IOKitLib.h>
#include <QNetworkInterface>

namespace deskflow {
struct DirectCable
{
  int index = 0;
  QString address;

  static bool isUsbNcm(const QString &name)
  {
    if (!name.startsWith("en"))
      return false;
    const auto device = IOServiceGetMatchingService(
        kIOMainPortDefault, IOBSDNameMatching(kIOMainPortDefault, 0, name.toUtf8().constData())
    );
    if (!device)
      return false;
    io_registry_entry_t parent = 0;
    const auto result = IORegistryEntryGetParentEntry(device, kIOServicePlane, &parent);
    IOObjectRelease(device);
    if (result != KERN_SUCCESS)
      return false;
    const bool supported =
        IOObjectConformsTo(parent, "AppleUSBNCM11Data") || IOObjectConformsTo(parent, "AppleUSBDeviceNCM11Data");
    IOObjectRelease(parent);
    return supported;
  }

  static bool validAddress(const QHostAddress &ip)
  {
    return ip.protocol() == QAbstractSocket::IPv4Protocol && ip.isLinkLocal();
  }

  static DirectCable find()
  {
    DirectCable cable;
    for (const auto &nic : QNetworkInterface::allInterfaces()) {
      if (!nic.flags().testFlag(QNetworkInterface::IsUp) || !nic.flags().testFlag(QNetworkInterface::IsRunning))
        continue;
      for (const auto &entry : nic.addressEntries()) {
        if (!validAddress(entry.ip()) || !isUsbNcm(nic.name()))
          continue;
        // Never guess which cable to use when several adapters qualify.
        if (cable.index)
          return {};
        cable = {nic.index(), entry.ip().toString()};
      }
    }
    return cable;
  }
};
} // namespace deskflow
