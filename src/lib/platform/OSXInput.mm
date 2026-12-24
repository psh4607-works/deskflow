// SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception

#include "platform/OSXInput.h"
#include "base/Log.h"

#import <AppKit/NSEvent.h>
#include <dlfcn.h>
#include <mutex>

namespace deskflow::mac {

void RemoteInput::parkCursor()
{
  if ([NSEvent pressedMouseButtons])
    return;

  const auto readDock = reinterpret_cast<void (*)(CGRect *)>(dlsym(RTLD_DEFAULT, "CoreDockGetRect"));
  if (!readDock)
    return;

  CGRect dock = CGRectNull;
  readDock(&dock);
  auto event = CGEventCreate(nullptr);
  if (!event)
    return;
  const auto pointer = CGEventGetLocation(event);
  CFRelease(event);
  CGDirectDisplayID display;
  uint32_t count = 0;
  if (CGGetDisplaysWithPoint(pointer, 1, &display, &count) != kCGErrorSuccess || !count)
    return;
  if (auto point = parkingPoint(CGDisplayBounds(display), dock, pointer))
    CGDisplayMoveCursorToPoint(display, *point);
}

namespace {
// MultitouchSupport has one callback per default device, without a context argument.
struct Contact
{
  int frame;
  double time;
  int index, stage, id, hand;
  float x, y, vx, vy;
  float reserved[12];
};
static_assert(sizeof(Contact) == 96);

std::mutex inputMutex;
Gesture gesture;
SwipeSettings swipes;
OSXInputTarget *receiver = nullptr;
int fingers = 0;
void *device = nullptr;
void (*stopDevice)(void *) = nullptr;

void onFrame(void *, Contact *contacts, int count, double time, int)
{
  std::lock_guard lock(inputMutex);
  if (!receiver || count < 0 || count > 16 || (count && !contacts))
    return;
  Frame frame;
  frame.time = time;
  for (int i = 0; i < count; ++i) {
    const auto &contact = contacts[i];
    if ((contact.stage != 3 && contact.stage != 4) || !(contact.x >= 0 && contact.x <= 1) ||
        !(contact.y >= 0 && contact.y <= 1))
      continue;
    const double y = contact.y * .65;
    if (frame.fingers == 1)
      frame.span = std::hypot(contact.x - frame.x, y - frame.y);
    ++frame.fingers;
    frame.x += contact.x;
    frame.y += y;
  }
  fingers = frame.fingers;
  if (fingers) {
    frame.x /= fingers;
    frame.y /= fingers;
  }
  const auto action = gesture.update(frame, swipes);
  if (auto swipe = gesture.takeSwipe())
    receiver->sendSwipe(*swipe);
  if (action != Action::None)
    receiver->sendShortcut(action);
}
} // namespace

void RemoteInput::start()
{
  static auto library =
      dlopen("/System/Library/PrivateFrameworks/MultitouchSupport.framework/MultitouchSupport", RTLD_LOCAL | RTLD_LAZY);
  if (!library || device)
    return;
  const auto create = reinterpret_cast<void *(*)()>(dlsym(library, "MTDeviceCreateDefault"));
  const auto start = reinterpret_cast<int (*)(void *, int)>(dlsym(library, "MTDeviceStart"));
  const auto subscribe =
      reinterpret_cast<void (*)(void *, decltype(&onFrame))>(dlsym(library, "MTRegisterContactFrameCallback"));
  stopDevice = reinterpret_cast<void (*)(void *)>(dlsym(library, "MTDeviceStop"));
  if (!create || !start || !subscribe || !stopDevice)
    return;
  device = create();
  if (!device)
    return;
  subscribe(device, onFrame);
  if (start(device, 0)) {
    LOG_WARN("unable to start trackpad shortcuts");
    stop();
  }
}

void RemoteInput::stop()
{
  setTarget(nullptr);
  if (device) {
    stopDevice(device);
    CFRelease(device);
    device = nullptr;
  }
}

void RemoteInput::setTarget(OSXInputTarget *target)
{
  std::lock_guard lock(inputMutex);
  receiver = target;
  if (!target)
    swipes = {};
  gesture = {};
  fingers = 0;
}

void RemoteInput::setSwipes(SwipeSettings settings)
{
  std::lock_guard lock(inputMutex);
  swipes = settings;
}

bool RemoteInput::suppressScroll()
{
  std::lock_guard lock(inputMutex);
  return fingers >= 4 || (fingers == 3 && SwipeSettings::accepts(swipes.horizontal | swipes.vertical, fingers));
}
} // namespace deskflow::mac
