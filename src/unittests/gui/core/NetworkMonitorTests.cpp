/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Chris Rizzitello <sithlord48@gmail.com>
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "NetworkMonitorTests.h"

#include "gui/core/NetworkMonitor.h"

#include "common/Settings.h"
#include "gui/core/CoreProcess.h"
#include "gui/widgets/StatusBar.h"
#include <QLabel>
#include <QSignalSpy>
#include <QTemporaryDir>

using namespace deskflow::gui;
void NetworkMonitorTests::testVirtualInterface()
{
  QVERIFY(NetworkMonitor::isVirtualInterface(QStringLiteral("vboxnet0")));
  QVERIFY(NetworkMonitor::isVirtualInterface(QStringLiteral("vboXnet0")));
  QVERIFY(NetworkMonitor::isVirtualInterface(QStringLiteral("vmnet0")));
  QVERIFY(NetworkMonitor::isVirtualInterface(QStringLiteral("docker-bridge")));
  QVERIFY(NetworkMonitor::isVirtualInterface(QStringLiteral("virbr0")));
  QVERIFY(NetworkMonitor::isVirtualInterface(QStringLiteral("veth0")));
  QVERIFY(NetworkMonitor::isVirtualInterface(QStringLiteral("br-0")));
  QVERIFY(NetworkMonitor::isVirtualInterface(QStringLiteral("tun0")));
  QVERIFY(NetworkMonitor::isVirtualInterface(QStringLiteral("utun0")));
  QVERIFY(NetworkMonitor::isVirtualInterface(QStringLiteral("awdl0")));
  QVERIFY(NetworkMonitor::isVirtualInterface(QStringLiteral("p2p0")));
  QVERIFY(NetworkMonitor::isVirtualInterface(QStringLiteral("llw0")));
  QVERIFY(NetworkMonitor::isVirtualInterface(QStringLiteral("anpi5")));
  QVERIFY(NetworkMonitor::isVirtualInterface(QStringLiteral("tap1")));

  QVERIFY(!NetworkMonitor::isVirtualInterface(QStringLiteral("eth0")));
  QVERIFY(!NetworkMonitor::isVirtualInterface(QStringLiteral("enp0s0f")));
  QVERIFY(!NetworkMonitor::isVirtualInterface(QStringLiteral("wifi")));
  QVERIFY(!NetworkMonitor::isVirtualInterface(QStringLiteral("wlan0")));
}
#ifdef Q_OS_MACOS
void NetworkMonitorTests::testScopedAddress()
{
  const auto interfaces = QNetworkInterface::allInterfaces();
  QVERIFY(!NetworkMonitor::linkAvailable(QHostAddress::LocalHost, {}));
  QVERIFY(NetworkMonitor::linkAvailable(QHostAddress::LocalHost, interfaces));
  QHostAddress address(QHostAddress::LocalHostIPv6);
  address.setScopeId(QStringLiteral("nonexistent-test-interface"));
  QVERIFY(!NetworkMonitor::linkAvailable(address, interfaces));
}
#endif

#ifdef Q_OS_MACOS
void NetworkMonitorTests::automaticDiscovery()
{
  if (!Settings::personalBuild())
    QSKIP("Personal macOS build only");
  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  Settings::setSettingsFile(dir.filePath("test.conf"));
  Settings::setStateFile(dir.filePath("test.state"));
  Settings::setValue(Settings::Client::RemoteHost, "manual.local");
  StatusBar status;
  status.setStatus(deskflow::core::ConnectionState::Connected, deskflow::core::ProcessState::Started, false);
  for (const auto *label : status.findChildren<QLabel *>())
    QVERIFY(!label->text().contains("manual.local"));
  Settings::setValue(Settings::Security::TlsEnabled, false);
  ServerConfig config;
  CoreProcess core(config);
  core.setMode(Settings::CoreMode::Client);
  core.start();
  QCOMPARE(core.processState(), deskflow::core::ProcessState::RetryPending);
  QVERIFY(core.link().status().contains("TLS"));
  QVERIFY(core.link().endpoint().address.isEmpty());
  QVERIFY(core.requested());
  QCOMPARE(Settings::value(Settings::Client::RemoteHost).toString(), "manual.local");
  core.stop();
  QCOMPARE(core.processState(), deskflow::core::ProcessState::Stopped);
  QVERIFY(!core.requested());
  Settings::setValue(Settings::Security::TlsEnabled, true);
  Settings::setValue(Settings::Security::CheckPeers, false);
  core.setMode(Settings::CoreMode::Server);
  core.start();
  QVERIFY(core.link().status().contains("TLS"));
  core.stop();
}

void NetworkMonitorTests::scopedDiscovery()
{
  QCOMPARE(ThunderboltLink::scopedAddress(QHostAddress("fe80::2")), "fe80::2%bridge0");
  QCOMPARE(ThunderboltLink::scopedAddress(QHostAddress("fe80::2%bridge0")), "fe80::2%bridge0");
  for (auto ip : {"fe80::2%en0", "fe80::2%bridge1", "::1", "ff02::1", "169.254.0.1", "192.168.1.1", "2001:db8::1"})
    QVERIFY(ThunderboltLink::scopedAddress(QHostAddress(ip)).isEmpty());
}

void NetworkMonitorTests::bridgeIntegration()
{
  const auto role = qEnvironmentVariable("DESKFLOW_TEST_BRIDGE");
  if (role != "server" && role != "client")
    QSKIP("Requires an isolated Thunderbolt test peer");
  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  Settings::setSettingsFile(dir.filePath("test.conf"));
  Settings::setStateFile(dir.filePath("test.state"));
  Settings::setValue(Settings::Core::ComputerName, "BridgeTest");
  Settings::setValue(Settings::Core::Port, 24983);
  Settings::setValue(Settings::Mac::ThunderboltAuto, true);
  ThunderboltLink link;
  connect(&link, &ThunderboltLink::statusChanged, this, [&] { qInfo() << link.status(); });
  link.start(role == "server");
  QTRY_COMPARE_WITH_TIMEOUT(link.endpoint().port, 24983, 9000);
  QVERIFY(link.endpoint().address.endsWith("%bridge0"));
  if (role == "client") {
    QCOMPARE(link.peer(), "BridgeTest");
    const auto oldAddress = link.endpoint().address;
    QTRY_VERIFY_WITH_TIMEOUT(link.endpoint().address.isEmpty(), 12000);
    QTRY_COMPARE_WITH_TIMEOUT(link.endpoint().port, 24984, 12000);
    QVERIFY(link.endpoint().address != oldAddress);
    QCOMPARE(link.endpoint().address, "fe80::1234%bridge0");
  } else {
    QTest::qWait(5000);
  }
  link.stop();
  QVERIFY(!link.active());
  QVERIFY(link.endpoint().address.isEmpty());
}
#endif

QTEST_MAIN(NetworkMonitorTests)
