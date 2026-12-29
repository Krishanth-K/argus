"""Offer one Face selection to Plasma per completed suspend. No unlock API."""

import os
from pathlib import Path
import time

import dbus
import dbus.service
from dbus.mainloop.glib import DBusGMainLoop
from gi.repository import GLib

NAME = "org.faceid.Wake"
LOGIN = "org.freedesktop.login1"
MANAGER = LOGIN + ".Manager"
ROOT = "/org/freedesktop/login1"
SESSION = LOGIN + ".Session"
PROPS = "org.freedesktop.DBus.Properties"


def snapshot(bus):
    def properties(path):
        return dbus.Interface(bus.get_object(LOGIN, path, introspect=False), PROPS)

    display = properties(f"{ROOT}/user/_{os.getuid()}").Get(LOGIN + ".User", "Display", timeout=1)
    session, path = display
    if not session:
        return None
    info = properties(path).GetAll(SESSION, timeout=1)
    if not (info["Active"] and not info["Remote"] and info["Type"] == "wayland"
            and info["Seat"][0] and info["User"][0] == os.getuid()):
        return None
    count = int(Path("/sys/power/suspend_stats/success").read_text())
    preparing = properties(ROOT).Get(MANAGER, "PreparingForSleep", timeout=1)
    return path, count, bool(info["LockedHint"]), bool(preparing)


class Cycle:
    def __init__(self):
        self.before = self.offer = None

    def prepare(self, sleeping, state, now):
        # Duplicate resume signals cannot extend or reissue an offer.
        if not sleeping and self.before is None:
            return
        previous = self.before
        self.before = self.offer = None
        if state is None:
            return
        path, count, locked, preparing = state
        if sleeping and preparing:
            self.before = (path, count)
        elif not sleeping and not preparing and locked and previous == (path, count - 1):
            self.offer = (path, count, now + 6)

    def claim(self, state, now):
        offer, self.offer = self.offer, None
        return bool(offer and now < offer[2] and state == (*offer[:2], True, False))


def now():
    return time.clock_gettime(time.CLOCK_BOOTTIME)


class Monitor(dbus.service.Object):
    def __init__(self, system, desktop):
        self.system = system
        self.cycle = Cycle()
        super().__init__(dbus.service.BusName(NAME, desktop, do_not_queue=True), "/Wake")
        system.add_signal_receiver(self.prepare, "PrepareForSleep", MANAGER, LOGIN, ROOT)
        system.add_signal_receiver(self.changed, "PropertiesChanged", PROPS, LOGIN,
                                   arg0=SESSION, path_keyword="path")
        system.add_signal_receiver(self.reset, "NameOwnerChanged", dbus.BUS_DAEMON_IFACE,
                                   dbus.BUS_DAEMON_NAME, arg0=LOGIN)

    def reset(self, *_):
        self.cycle = Cycle()

    def changed(self, _, changes, invalidated, path):
        if self.cycle.offer and path == self.cycle.offer[0]:
            if (not changes.get("LockedHint", True) or not changes.get("Active", True)
                    or {"LockedHint", "Active"}.intersection(invalidated)):
                self.reset()

    def state(self):
        try:
            return snapshot(self.system)
        except (OSError, ValueError, KeyError, dbus.DBusException):
            return None

    def prepare(self, sleeping):
        self.cycle.prepare(sleeping, self.state(), now())

    @dbus.service.method(NAME, in_signature="", out_signature="b")
    def Claim(self):
        return self.cycle.claim(self.state() if self.cycle.offer else None, now())


if __name__ == "__main__":
    DBusGMainLoop(set_as_default=True)
    monitor = Monitor(dbus.SystemBus(), dbus.SessionBus())
    GLib.MainLoop().run()
