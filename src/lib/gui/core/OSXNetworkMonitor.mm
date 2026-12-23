// SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception

#include "NetworkMonitor.h"
#include "common/Settings.h"

#import <AppKit/NSWorkspace.h>
#include <QDebug>
#include <QSocketNotifier>
#include <QTimer>
#import <SystemConfiguration/SystemConfiguration.h>
#include <fcntl.h>
#include <net/route.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

namespace deskflow::gui {

struct NetworkMonitor::Watch
{
  SCDynamicStoreRef store = nullptr;
  CFRunLoopSourceRef source = nullptr;
  id wake = nil;
  QSocketNotifier *routes = nullptr;

  ~Watch()
  {
    if (routes) {
      const auto fd = routes->socket();
      delete routes;
      ::close(fd);
    }
  }
};

// A VPN can remove the scoped prefix without changing the bridge address or link state.
static bool linkLocalRouteChanged(int fd)
{
  struct
  {
    rt_msghdr header;
    sockaddr_in6 destination;
  } message{};
  const auto size = recv(fd, &message, sizeof(message), MSG_DONTWAIT);
  const auto &header = message.header;
  if (size < static_cast<ssize_t>(sizeof(message)) || header.rtm_version != RTM_VERSION ||
      !(header.rtm_addrs & RTA_DST) || (header.rtm_flags & RTF_LLINFO))
    return false;
  if (header.rtm_type != RTM_ADD && header.rtm_type != RTM_DELETE && header.rtm_type != RTM_CHANGE)
    return false;
  return message.destination.sin6_family == AF_INET6 && IN6_IS_ADDR_LINKLOCAL(&message.destination.sin6_addr);
}

bool NetworkMonitor::linkAvailable(const QHostAddress &local, const QList<QNetworkInterface> &interfaces)
{
  for (const auto &interface : interfaces) {
    const auto flags = interface.flags();
    if (!flags.testFlag(QNetworkInterface::IsUp) || !flags.testFlag(QNetworkInterface::IsRunning))
      continue;
    const auto scope = local.scopeId();
    if (!scope.isEmpty() && scope != interface.name() && scope != QString::number(interface.index()))
      continue;
    for (const auto &entry : interface.addressEntries()) {
      if (entry.ip() == local)
        return true;
    }
  }
  return false;
}

void NetworkMonitor::watchNetwork()
{
  // Debounce bursts of link, address and VPN changes without a repeating server timer.
  m_checkTimer->setSingleShot(true);
  m_checkTimer->setInterval(250);
  SCDynamicStoreContext context{0, m_checkTimer, nullptr, nullptr, nullptr};
  const auto changed = [](SCDynamicStoreRef, CFArrayRef, void *info) { static_cast<QTimer *>(info)->start(); };
  m_watch = new Watch;
  auto &watch = *m_watch;
  if (Settings::thunderboltAuto()) {
    const int fd = socket(PF_ROUTE, SOCK_RAW, AF_INET6);
    if (fd >= 0) {
      fcntl(fd, F_SETFD, FD_CLOEXEC);
      watch.routes = new QSocketNotifier(fd, QSocketNotifier::Read, this);
      connect(watch.routes, &QSocketNotifier::activated, this, [this, fd] {
        if (linkLocalRouteChanged(fd))
          m_checkTimer->start();
      });
    } else {
      qWarning("Unable to monitor Thunderbolt IPv6 routes (%d)", errno);
    }
  }
  watch.store = SCDynamicStoreCreate(nullptr, CFSTR("Deskflow network events"), changed, &context);
  NSArray *patterns = @[
    @"State:/Network/Interface/.*/Link", @"State:/Network/Interface/.*/IPv[46]", @"State:/Network/Global/IPv[46]"
  ];
  if (watch.store && SCDynamicStoreSetNotificationKeys(watch.store, nullptr, (__bridge CFArrayRef)patterns))
    watch.source = SCDynamicStoreCreateRunLoopSource(nullptr, watch.store, 0);
  if (watch.source)
    CFRunLoopAddSource(CFRunLoopGetMain(), watch.source, kCFRunLoopCommonModes);
  else
    qWarning("Unable to subscribe to macOS link changes");
  watch.wake = [NSWorkspace.sharedWorkspace.notificationCenter addObserverForName:NSWorkspaceDidWakeNotification
                                                                           object:nil
                                                                            queue:nil
                                                                       usingBlock:^(NSNotification *) {
                                                                         m_checkTimer->start();
                                                                       }];
}

void NetworkMonitor::unwatchNetwork()
{
  if (!m_watch)
    return;
  [NSWorkspace.sharedWorkspace.notificationCenter removeObserver:m_watch->wake];
  if (m_watch->source) {
    CFRunLoopRemoveSource(CFRunLoopGetMain(), m_watch->source, kCFRunLoopCommonModes);
    CFRelease(m_watch->source);
  }
  if (m_watch->store)
    CFRelease(m_watch->store);
  delete m_watch;
  m_watch = nullptr;
  m_checkTimer->setSingleShot(false);
}

} // namespace deskflow::gui
