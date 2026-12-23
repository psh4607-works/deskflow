// SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
#include "ThunderboltLink.h"
#include "common/Settings.h"

#include <QSocketNotifier>
#include <QUuid>
#include <QtEndian>
#include <SystemConfiguration/SystemConfiguration.h>
#include <algorithm>
#include <dns_sd.h>
#include <functional>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

namespace deskflow::gui {
namespace {

constexpr auto serviceType = "_deskflow-tb._tcp";
constexpr auto bridge = "bridge0";

// The notifier and its DNS-SD reference must be retired together, on the GUI thread.
class Operation : public QObject
{
public:
  DNSServiceRef ref = nullptr;
  ~Operation() override
  {
    delete m_notifier;
    if (ref)
      DNSServiceRefDeallocate(ref);
  }

  void watch(DNSServiceErrorType error, const std::function<void(int)> &fail)
  {
    if (error) {
      fail(error);
      return;
    }
    m_notifier = new QSocketNotifier(DNSServiceRefSockFD(ref), QSocketNotifier::Read, this);
    connect(m_notifier, &QSocketNotifier::activated, this, [this, fail] {
      if (const auto result = DNSServiceProcessResult(ref)) {
        m_notifier->setEnabled(false);
        fail(result);
      }
    });
  }

private:
  QSocketNotifier *m_notifier = nullptr;
};
} // namespace

QString ThunderboltLink::scopedAddress(QHostAddress address)
{
  if (address.protocol() != QAbstractSocket::IPv6Protocol || !address.isLinkLocal() ||
      (!address.scopeId().isEmpty() && address.scopeId() != bridge))
    return {};
  address.setScopeId(bridge);
  return address.toString();
}

class ThunderboltLink::Discovery : public QObject
{
public:
  Discovery(ThunderboltLink &owner, int index, const QString &local)
      : link(owner),
        interfaceIndex(index),
        address(local),
        direct(DirectCable::validAddress(QHostAddress(local)))
  {
    if (link.m_server) {
      const auto port = Settings::value(Settings::Core::Port).toUInt();
      if (!port || port > 65535) {
        publish({}, ThunderboltLink::tr("Invalid server port"));
        return;
      }
      // A fresh instance name makes address changes visible even with a cached SRV record.
      const auto id = QUuid::createUuid().toString(QUuid::WithoutBraces).toUtf8();
      const auto ip = address.section('%', 0, 0).toLatin1();
      const auto name = Settings::value(Settings::Core::ComputerName).toString().toUtf8().left(240);
      TXTRecordRef txt;
      TXTRecordCreate(&txt, 0, nullptr);
      auto error = TXTRecordSetValue(&txt, direct ? "ip4" : "ip6", ip.size(), ip.constData());
      if (!error)
        error = TXTRecordSetValue(&txt, "name", name.size(), name.constData());
      if (!error)
        error = DNSServiceRegister(
            &operation.ref, 0, index, id.constData(), serviceType, "local.", nullptr, qToBigEndian(quint16(port)),
            TXTRecordGetLength(&txt), TXTRecordGetBytesPtr(&txt), registered, this
        );
      TXTRecordDeallocate(&txt);
      serverPort = quint16(port);
      operation.watch(error, failure());
    } else {
      publish({}, ThunderboltLink::tr("Looking for a Thunderbolt server…"));
      operation.watch(DNSServiceBrowse(&operation.ref, 0, index, serviceType, "local.", browse, this), failure());
    }
  }

  ThunderboltLink &link;
  const uint32_t interfaceIndex;
  const QString address;
  const bool direct;
  Endpoint target;
  QString status;
  QString peer;
  bool ambiguous = false;
  bool unavailable = false;

private:
  void publish(Endpoint endpoint, const QString &text, const QString &name = {})
  {
    target = endpoint;
    status = text;
    peer = name;
    if (link.m_discovery.get() == this || link.m_direct.get() == this)
      link.selectEndpoint();
  }

  Operation operation;
  std::unique_ptr<Operation> resolver;
  QSet<QByteArray> instances;
  quint16 serverPort = 0;

  std::function<void(int)> failure()
  {
    // Never deallocate DNSServiceRef inside its callback.
    return [this](int error) { QTimer::singleShot(0, this, [this, error] { link.failed(this, error); }); };
  }

  static void registered(
      DNSServiceRef, DNSServiceFlags, DNSServiceErrorType error, const char *, const char *, const char *, void *context
  )
  {
    auto &self = *static_cast<Discovery *>(context);
    if (error)
      return self.failure()(error);
    self.publish({self.address, self.serverPort}, ThunderboltLink::tr("Thunderbolt server ready"));
  }

  static void browse(
      DNSServiceRef, DNSServiceFlags flags, uint32_t index, DNSServiceErrorType error, const char *name, const char *,
      const char *, void *context
  )
  {
    auto &self = *static_cast<Discovery *>(context);
    if (error)
      return self.failure()(error);
    if (index != self.interfaceIndex)
      return;
    if (flags & kDNSServiceFlagsAdd)
      self.instances.insert(name);
    else
      self.instances.remove(name);
    if (flags & kDNSServiceFlagsMoreComing)
      return;
    self.resolver.reset();
    self.ambiguous = self.instances.size() > 1;
    if (self.instances.size() != 1) {
      self.publish(
          {}, self.instances.isEmpty() ? ThunderboltLink::tr("Looking for a Thunderbolt server…")
                                       : ThunderboltLink::tr("Multiple servers found. Select Manual to choose one.")
      );
      return;
    }
    self.resolver = std::make_unique<Operation>();
    auto &query = *self.resolver;
    query.watch(
        DNSServiceResolve(
            &query.ref, 0, index, self.instances.constBegin()->constData(), serviceType, "local.", resolve, &self
        ),
        self.failure()
    );
  }

  static void resolve(
      DNSServiceRef, DNSServiceFlags, uint32_t index, DNSServiceErrorType error, const char *, const char *,
      uint16_t port, uint16_t length, const unsigned char *txt, void *context
  )
  {
    auto &self = *static_cast<Discovery *>(context);
    if (error)
      return self.failure()(error);
    if (index != self.interfaceIndex)
      return;
    const auto field = [&](const char *key) {
      uint8_t size = 0;
      auto value = static_cast<const char *>(TXTRecordGetValuePtr(length, txt, key, &size));
      return value ? QString::fromUtf8(value, size) : QString();
    };
    // Discovery supplies routing only. The existing TLS fingerprint flow authenticates the peer.
    const QHostAddress ip(field(self.direct ? "ip4" : "ip6"));
    const auto remote = self.direct ? (DirectCable::validAddress(ip) ? ip.toString() : QString()) : scopedAddress(ip);
    if (remote.isEmpty() || remote == self.address || !port) {
      self.publish({}, ThunderboltLink::tr("Invalid Thunderbolt server address"));
      return;
    }
    if (!self.direct && !self.link.hasRoute(index, remote)) {
      self.publish({}, ThunderboltLink::tr("Waiting for Thunderbolt IPv6 route…"));
      return;
    }
    self.publish(
        {remote, qFromBigEndian(port)}, ThunderboltLink::tr("Thunderbolt server found"), field("name").simplified()
    );
  }
};

ThunderboltLink::ThunderboltLink(QObject *parent) : QObject(parent)
{
  m_retry.setSingleShot(true);
  connect(&m_retry, &QTimer::timeout, this, &ThunderboltLink::refresh);
  connect(&m_monitor, &NetworkMonitor::networkChanged, this, &ThunderboltLink::refresh);
}

ThunderboltLink::~ThunderboltLink() = default;

void ThunderboltLink::start(bool server)
{
  m_server = server;
  m_active = true;
  m_monitor.startMonitoring();
}

void ThunderboltLink::stop()
{
  m_active = false;
  m_power.setCableConnected(false);
  m_retry.stop();
  m_monitor.stopMonitoring();
  m_direct.reset();
  m_discovery.reset();
  update({}, {});
}

void ThunderboltLink::update(Endpoint endpoint, const QString &status, const QString &peer)
{
  const bool changed = endpoint != m_endpoint;
  if (!changed && status == m_status && peer == m_peer)
    return;
  m_endpoint = endpoint;
  m_status = status;
  m_peer = peer;
  Q_EMIT statusChanged();
  if (changed && m_active)
    Q_EMIT endpointChanged();
}

void ThunderboltLink::failed(Discovery *source, int error)
{
  qWarning("Thunderbolt Bonjour error on interface %u: %d", source->interfaceIndex, error);
  source->unavailable = true;
  source->target = {};
  source->status = tr("Bonjour unavailable (%1). Check Local Network access.").arg(error);
  selectEndpoint();
  if (error != kDNSServiceErr_PolicyDenied)
    m_retry.start(5000);
}

void ThunderboltLink::selectEndpoint()
{
  auto *primary = m_discovery.get();
  auto *usb = m_direct.get();
  const bool differentPeers =
      primary && usb && !primary->peer.isEmpty() && !usb->peer.isEmpty() && primary->peer != usb->peer;
  if (differentPeers || (primary && primary->ambiguous) || (usb && usb->ambiguous)) {
    update({}, tr("Multiple servers found. Select Manual to choose one."));
    return;
  }
  const bool registering = m_server && primary && primary->status.isEmpty();
  auto *selected = primary && (!primary->target.address.isEmpty() || registering) ? primary : usb;
  if (!selected || selected->target.address.isEmpty()) {
    const auto *waiting = primary ? primary : usb;
    update({}, registering ? tr("Starting Bonjour…") : waiting ? waiting->status : m_waitStatus);
    return;
  }
  auto endpoint = selected->target;
  if (usb && (m_server || selected == usb)) {
    endpoint.directAddress = usb->address;
    endpoint.directIndex = usb->interfaceIndex;
  }
  update(endpoint, selected->status, selected->peer);
}

bool ThunderboltLink::hasRoute(int index, const QString &peer) const
{
  // Before discovery (and on the listening side), check the bridge's link-local prefix.
  // UDP connect asks the kernel to select a route without transmitting a datagram.
  const auto ip = QHostAddress(peer.isEmpty() ? QStringLiteral("fe80::1") : peer).toIPv6Address();
  sockaddr_in6 destination{};
  destination.sin6_len = sizeof(destination);
  destination.sin6_family = AF_INET6;
  destination.sin6_scope_id = index;
  destination.sin6_port = htons(9);
  std::copy_n(ip.c, sizeof(destination.sin6_addr), destination.sin6_addr.s6_addr);
  const int fd = socket(AF_INET6, SOCK_DGRAM, 0);
  if (fd < 0) {
    qWarning("Unable to check Thunderbolt route (%d)", errno);
    return true;
  }
  const int result = ::connect(fd, reinterpret_cast<const sockaddr *>(&destination), sizeof(destination));
  const int error = errno;
  ::close(fd);
  return result == 0 || (error != EHOSTUNREACH && error != ENETUNREACH && error != EADDRNOTAVAIL && error != ENETDOWN);
}

void ThunderboltLink::refresh()
{
  if (!m_active)
    return;
  if (!Settings::value(Settings::Security::TlsEnabled).toBool() ||
      (m_server && !Settings::value(Settings::Security::CheckPeers).toBool())) {
    m_power.setCableConnected(false);
    m_direct.reset();
    m_discovery.reset();
    update({}, ThunderboltLink::tr("Enable TLS and peer fingerprint checks in Settings"));
    return;
  }
  const auto interface = QNetworkInterface::interfaceFromName(bridge);
  // IFF_RUNNING may remain set on a bridge with no active member.
  const auto state = SCDynamicStoreCopyValue(nullptr, CFSTR("State:/Network/Interface/bridge0/Link"));
  const bool active = state && CFGetTypeID(state) == CFDictionaryGetTypeID() &&
                      CFDictionaryGetValue(static_cast<CFDictionaryRef>(state), kSCPropNetLinkActive) == kCFBooleanTrue;
  if (state)
    CFRelease(state);
  m_power.setCableConnected(active);
  QString local;
  if (active && interface.index() > 0 && interface.flags().testFlag(QNetworkInterface::IsUp) &&
      interface.flags().testFlag(QNetworkInterface::IsRunning)) {
    for (const auto &entry : interface.addressEntries()) {
      local = scopedAddress(entry.ip());
      if (!local.isEmpty())
        break;
    }
  }
  const auto usb = active ? directCable() : DirectCable{};
  const auto peer = m_discovery && !m_server && m_discovery->address == local ? m_discovery->target.address : QString();
  m_waitStatus = tr("Waiting for Thunderbolt cable…");
  if (!local.isEmpty() && !hasRoute(interface.index(), peer)) {
    local.clear();
    m_waitStatus = tr("Waiting for Thunderbolt IPv6 route…");
  }
  const auto sync = [this](std::unique_ptr<Discovery> &slot, int index, const QString &address) {
    if (slot && !slot->unavailable && slot->interfaceIndex == uint32_t(index) && slot->address == address)
      return;
    slot.reset();
    if (!address.isEmpty())
      slot = std::make_unique<Discovery>(*this, index, address);
  };
  sync(m_discovery, interface.index(), local);
  sync(m_direct, usb.index, usb.address);
  selectEndpoint();
}
} // namespace deskflow::gui
