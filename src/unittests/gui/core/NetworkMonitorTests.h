/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Chris Rizzitello <sithlord48@gmail.com>
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include <QTest>

class NetworkMonitorTests : public QObject
{
  Q_OBJECT
private Q_SLOTS:
  // Test are run in order top to bottom
  void testVirtualInterface();
#ifdef Q_OS_MACOS
  void testScopedAddress();
  void automaticDiscovery();
  void scopedDiscovery();
  void routeRecovery();
  void directFallback();
  void routeSubscription();
  void powerDialog();
  void idleSleepOnBridge();
  void bridgeIntegration();
#endif
};
