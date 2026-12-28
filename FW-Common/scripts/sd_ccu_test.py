#!/usr/bin/env python3
"""Laptop side of the SOME/IP-SD test: a minimal CCU (SD client), standard library only.

The ZECU runs FW-ESP/main/W5500_Test.c. Laptop Ethernet adapter: 10.0.0.10 / 255.255.255.0.
The ZECU offers two services: Light 0x1001 (brightness) and Distance 0x1002 (fake sensor, offered 3 s after start).
Their address is NOT known here: it is taken from the Offers. The front ECU (10.0.0.30) uses Instance ID 1;
--instance 2 is for a second ECU that offers the same services (not built today).

Steps, each one is a PASS / FAIL check:
  1  Find (multicast) -> Offer            both services, IP and port learned from the Offer
  2  Subscribe (unicast) -> Ack           one eventgroup per service
  3  Light: initial event 0x8001          the field value comes right after the Ack
  4  Light: SetBrightness -> RESPONSE     request sent to the address from the Offer
  5  Light: event 0x8001, new value       update on change
  6  Distance: event 0x8002               cyclic, every 2 s
  7  subscriptions kept for > 1 TTL       Subscribe sent again on every Offer
  8  StopSubscribe Distance only          no more 0x8002, Light still answers and sends its event
  9  30 x GetBrightness                   every request must be answered: measures lost datagrams

The LOSS REPORT after the summary says which datagrams were lost and in which direction:
  ZECU -> laptop  gaps in the Session IDs of the Offers, SubscribeAcks and events (each one counts up by 1)
  laptop -> ZECU  Subscribes without SubscribeAck that no gap explains
  no RESPONSE     direction unknown here: look for its session=0x.... in the ZECU log (RX line there = answer lost)

Usage:
  python sd_ccu_test.py              run the checks, exit code 0 = all passed
  python sd_ccu_test.py --monitor    after the checks subscribe again and print everything until Ctrl+C
  python sd_ccu_test.py --instance 2 test the back ECU (default 1: front ECU)
"""

import argparse
import select
import socket
import struct
import sys
import time

SD_PORT = 30490
SD_GROUP = "224.244.224.245"
SD_SERVICE, SD_METHOD = 0xFFFF, 0x8100

LIGHT, DISTANCE = 0x1001, 0x1002
NAMES = {LIGHT: "Light", DISTANCE: "Distance"}
MAJOR, EVENTGROUP = 1, 0x0001  # Same values for both services
METHOD_SET, METHOD_GET = 0x0001, 0x0002
EVENT_BRIGHTNESS, EVENT_DISTANCE = 0x8001, 0x8002
CLIENT_ID = 0x0001

FIND, OFFER, SUBSCRIBE, SUBSCRIBE_ACK = 0x00, 0x01, 0x06, 0x07
FLAG_REBOOT, FLAG_UNICAST = 0x80, 0x40
OPT_IPV4_ENDPOINT, PROTO_UDP = 0x04, 0x11
MT_REQUEST, MT_NOTIFICATION, MT_RESPONSE = 0x00, 0x02, 0x80

SUBSCRIBE_TTL_S = 3
EVENT_SILENCE_S = 2.5  # Longer than the 2 s cycle of event 0x8002
PROBE_COUNT, PROBE_PERIOD_S = 30, 0.2  # Step 9
SESSION_JUMP_MAX = 100  # A bigger gap is a restart of the ZECU, not lost datagrams
IN_FLIGHT_S = 1.0  # A Subscribe younger than this may still get its Ack


# --------------------------------------------------------------------------------------------------------------------
# Message format
# --------------------------------------------------------------------------------------------------------------------
def someip(service, method, client, session, msg_type, payload=b"", version=1):
    """16 byte SOME/IP header + payload. Length counts from Client ID on."""
    return struct.pack(">HHIHHBBBB", service, method, 8 + len(payload), client, session, 1, version, msg_type, 0) + payload


def someip_split(data):
    """Return every message of one datagram as (service, method, client, session, type, return code, payload)."""
    messages, pos = [], 0
    while len(data) - pos >= 16:
        service, method, length, client, session, _, _, mtype, rcode = struct.unpack_from(">HHIHHBBBB", data, pos)
        if length < 8 or length > len(data) - pos - 8:
            break
        messages.append((service, method, client, session, mtype, rcode, data[pos + 16:pos + 8 + length]))
        pos += 8 + length
    return messages


def sd_message(session, reboot, entry, option=b""):
    """SD message with one entry and at most one option."""
    flags = FLAG_UNICAST | (FLAG_REBOOT if reboot else 0)
    payload = struct.pack(">B3xI", flags, len(entry)) + entry + struct.pack(">I", len(option)) + option
    return someip(SD_SERVICE, SD_METHOD, 0, session, MT_NOTIFICATION, payload)


def find_entry(service, instance):
    """Find: this instance, any minor version."""
    return struct.pack(">BBBBHHII", FIND, 0, 0, 0, service, instance, (MAJOR << 24) | SUBSCRIBE_TTL_S, 0xFFFFFFFF)


def subscribe_entry(service, instance, ttl):
    """Subscribe with one option (index 0); ttl = 0 is StopSubscribe."""
    return struct.pack(">BBBBHHIHH", SUBSCRIBE, 0, 0, 0x10, service, instance, (MAJOR << 24) | ttl, 0, EVENTGROUP)


def endpoint_option(ip, port):
    """IPv4 Endpoint option: where the ZECU must send the events."""
    return struct.pack(">HBB4sBBH", 9, OPT_IPV4_ENDPOINT, 0, socket.inet_aton(ip), 0, PROTO_UDP, port)


def sd_parse(payload):
    """Return (flags, entries); each entry is a dict, 'endpoint' = its first IPv4 UDP Endpoint option or None."""
    if len(payload) < 12:
        raise ValueError("SD payload too short")
    flags, entries_len = struct.unpack_from(">B3xI", payload)
    if entries_len % 16 or 8 + entries_len + 4 > len(payload):
        raise ValueError("bad Length of Entries")
    options_len = struct.unpack_from(">I", payload, 8 + entries_len)[0]
    pos = 12 + entries_len
    end = pos + options_len
    if end > len(payload):
        raise ValueError("bad Length of Options")

    options = []
    while pos + 3 <= end:
        length, otype = struct.unpack_from(">HB", payload, pos)
        if pos + 3 + length > end:
            raise ValueError("bad option Length")
        endpoint = None
        if otype == OPT_IPV4_ENDPOINT and length == 9:
            addr, proto, port = struct.unpack_from(">4sxBH", payload, pos + 4)
            if proto == PROTO_UDP:
                endpoint = (socket.inet_ntoa(addr), port)
        options.append(endpoint)
        pos += 3 + length

    entries = []
    for ofs in range(8, 8 + entries_len, 16):
        etype, idx1, idx2, counts, service, instance, ver_ttl, last = struct.unpack_from(">BBBBHHII", payload, ofs)
        refs = options[idx1:idx1 + (counts >> 4)] + options[idx2:idx2 + (counts & 0x0F)]
        entries.append({"type": etype, "service": service, "instance": instance, "major": ver_ttl >> 24,
                        "ttl": ver_ttl & 0xFFFFFF, "eventgroup": last & 0xFFFF,
                        "endpoint": next((ref for ref in refs if ref), None)})
    return flags, entries


class TxSession:
    """Session ID + Reboot flag of one sending relation: 1..0xFFFF, Reboot = 1 until the first wrap."""

    def __init__(self):
        self.session, self.reboot = 1, True

    def take(self):
        value = (self.session, self.reboot)
        self.session += 1
        if self.session > 0xFFFF:
            self.session, self.reboot = 1, False
        return value


# --------------------------------------------------------------------------------------------------------------------
# CCU
# --------------------------------------------------------------------------------------------------------------------
class RemoteService:
    """What the CCU knows about one service. Empty until its Offer arrives."""

    def __init__(self, service_id):
        self.id = service_id
        self.name = f"{NAMES[service_id]} 0x{service_id:04X}"
        self.endpoint = None      # (ip, port) of the service, from the Endpoint option of the Offer
        self.sd_peer = None       # (ip, port) that sent the Offer
        self.expire = 0.0         # Time the Offer TTL runs out
        self.is_subscribing = False
        self.acks = self.nacks = 0


class Ccu:
    def __init__(self, ip, port, instance):
        self.ip, self.port, self.instance = ip, port, instance
        self.start = time.monotonic()
        self.multicast, self.unicast = TxSession(), TxSession()
        self.request_session = 0
        self.services = {service_id: RemoteService(service_id) for service_id in NAMES}
        self.events = []          # (time, event id, value)
        self.responses = {}       # session -> (return code, payload)
        self.brightness = None    # Last value the ZECU reported (event or RESPONSE)
        self.last_session = {}    # Stream name -> last Session ID received
        self.lost = {}            # Stream name -> datagrams missing in its Session ID sequence
        self.subscribe_times = []  # Time of every Subscribe sent (StopSubscribe gets no Ack, not counted)
        self.unanswered = []      # (session, method, time) of every REQUEST without RESPONSE in time
        self.late = {}            # Session -> delay in s of a RESPONSE that came after the timeout

        # One SD socket: receives the group and unicast on 30490. Bound to the adapter on Windows; Linux only
        # delivers multicast to a socket bound to any address or to the group.
        self.sd = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        self.sd.bind((ip if sys.platform == "win32" else "", SD_PORT))
        self.sd.setsockopt(socket.IPPROTO_IP, socket.IP_MULTICAST_IF, socket.inet_aton(ip))
        self.sd.setsockopt(socket.IPPROTO_IP, socket.IP_MULTICAST_TTL, 1)
        self.sd.setsockopt(socket.IPPROTO_IP, socket.IP_ADD_MEMBERSHIP, socket.inet_aton(SD_GROUP) + socket.inet_aton(ip))
        self.app = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        self.app.bind((ip, port))

    def log(self, text):
        print(f"    [{self.now():7.3f}] {text}", flush=True)

    def now(self):
        return time.monotonic() - self.start

    def track_session(self, stream, session):
        """Session IDs of one sender count 1, 2, ... 0xFFFF, 1: every gap is a datagram that never arrived."""
        last = self.last_session.get(stream)
        self.last_session[stream] = session
        if last is None:
            return
        gap = (session - (last % 0xFFFF + 1)) % 0xFFFF
        if gap == 0:
            return
        if gap > SESSION_JUMP_MAX:
            self.log(f"!!  {stream}: Session ID {last} -> {session}, ZECU restarted?")
            return
        self.lost[stream] = self.lost.get(stream, 0) + gap
        self.log(f"!!  LOST {gap} datagram(s) ZECU -> laptop: {stream}, Session ID {last} -> {session}")

    # Sending
    def send_find(self, service):
        self.sd.sendto(sd_message(*self.multicast.take(), find_entry(service.id, self.instance)), (SD_GROUP, SD_PORT))
        self.log(f"SD  -> Find {service.name} (multicast)")

    def send_subscribe(self, service, ttl=SUBSCRIBE_TTL_S):
        message = sd_message(*self.unicast.take(), subscribe_entry(service.id, self.instance, ttl),
                             endpoint_option(self.ip, self.port))
        self.sd.sendto(message, service.sd_peer)
        if ttl:
            self.subscribe_times.append(time.monotonic())
        name = "Subscribe" if ttl else "StopSubscribe"
        self.log(f"SD  -> {name} {service.name}, events to {self.ip}:{self.port} (unicast)")

    def call(self, service, method, payload=b"", timeout=1.0):
        """Send a REQUEST to the address from the Offer, return (return code, payload) or None."""
        self.request_session = self.request_session % 0xFFFF + 1
        session = self.request_session
        self.app.sendto(someip(service.id, method, CLIENT_ID, session, MT_REQUEST, payload, MAJOR), service.endpoint)
        self.log(f"APP -> REQUEST {service.name} method 0x{method:04X} session 0x{session:04X} "
                 f"payload [{payload.hex(' ')}] to {service.endpoint[0]}:{service.endpoint[1]}")
        sent = self.now()
        if not self.run(timeout, lambda: session in self.responses):
            self.unanswered.append((session, method, sent))
            self.log(f"!!  no RESPONSE to session 0x{session:04X} within {timeout} s")
        return self.responses.pop(session, None)

    # Receiving
    def run(self, seconds, until=lambda: False):
        """Handle datagrams until the condition is true (return True) or the time is over (return False)."""
        deadline = time.monotonic() + seconds
        while not until():
            left = deadline - time.monotonic()
            if left <= 0:
                return False
            for sock in select.select([self.sd, self.app], [], [], min(left, 0.1))[0]:
                try:
                    data, source = sock.recvfrom(2048)
                except ConnectionResetError:
                    continue  # Windows: ICMP "port unreachable" of an earlier send
                for message in someip_split(data):
                    if sock is self.sd:
                        self.on_sd(message, source)
                    else:
                        self.on_app(message, source)
            for service in self.services.values():
                if service.endpoint and time.monotonic() > service.expire:
                    self.log(f"SD  !! {service.name}: Offer TTL ran out, service lost")
                    service.endpoint = None
        return True

    def on_sd(self, message, source):
        service_id, method, _, session, _, _, payload = message
        if source[0] == self.ip or (service_id, method) != (SD_SERVICE, SD_METHOD):
            return
        try:
            flags, entries = sd_parse(payload)
        except ValueError as error:
            self.log(f"SD  <- {source[0]} malformed: {error}")
            return
        # shortcut: the stream is told by the entry type (this ZECU sends Offers by multicast, Acks by unicast, one
        # entry per message); track the real destination address if a test sends a unicast Find.
        kinds = {entry["type"] for entry in entries}
        if OFFER in kinds:
            self.track_session(f"SD multicast (Offers) from {source[0]}", session)
        elif SUBSCRIBE_ACK in kinds:
            self.track_session(f"SD unicast (SubscribeAcks) from {source[0]}", session)
        for entry in entries:
            service = self.services.get(entry["service"])
            if service is None or entry["instance"] != self.instance:
                continue  # Other service, or the other board
            if entry["type"] == OFFER:
                self.on_offer(service, entry, source, session, flags)
            elif entry["type"] == SUBSCRIBE_ACK:
                if entry["ttl"]:
                    service.acks += 1
                else:
                    service.nacks += 1
                name = "SubscribeAck" if entry["ttl"] else "SubscribeNACK"
                self.log(f"SD  <- {name} {service.name} TTL {entry['ttl']}")

    def on_offer(self, service, entry, source, session, flags):
        if entry["ttl"] == 0:
            self.log(f"SD  <- StopOffer {service.name}: service gone")
            service.endpoint = None
            return
        if entry["endpoint"] is None:
            self.log(f"SD  <- Offer {service.name} without UDP endpoint, ignored")
            return
        service.endpoint, service.sd_peer = entry["endpoint"], source
        service.expire = time.monotonic() + entry["ttl"]
        self.log(f"SD  <- Offer {service.name} at {service.endpoint[0]}:{service.endpoint[1]} TTL {entry['ttl']} "
                 f"session {session} reboot {flags >> 7}")
        # Every Offer renews the subscription [PRS_SOMEIPSD_00449]
        if service.is_subscribing:
            self.send_subscribe(service)

    def on_app(self, message, source):
        service_id, method, client, session, mtype, rcode, payload = message
        if service_id not in self.services:
            return
        if mtype == MT_NOTIFICATION:
            value = int.from_bytes(payload, "big")
            self.events.append((time.monotonic(), method, value))
            self.log(f"APP <- EVENT {self.services[service_id].name} event 0x{method:04X} = {value} session {session}")
            self.track_session(f"event 0x{method:04X} ({NAMES[service_id]})", session)
            if method == EVENT_BRIGHTNESS:
                self.brightness = value
        elif client == CLIENT_ID:
            self.responses[session] = (rcode, payload)
            self.log(f"APP <- type 0x{mtype:02X} rc 0x{rcode:02X} session 0x{session:04X} payload [{payload.hex(' ')}] "
                     f"from {source[0]}")
            if (service_id, mtype, rcode, len(payload)) == (LIGHT, MT_RESPONSE, 0, 1):
                self.brightness = payload[0]  # SetBrightness and GetBrightness both answer the current value
            for asked, _, sent in self.unanswered:
                if asked == session:
                    self.late[session] = self.now() - sent
                    self.log(f"!!  RESPONSE to session 0x{session:04X} came {self.late[session]:.3f} s after the REQUEST")

    def loss_report(self):
        """Print which datagrams were lost, and in which direction."""
        print("\n===== LOSS REPORT =====")
        print("  ZECU -> laptop (gaps in the Session IDs):")
        for stream in sorted(self.last_session):
            print(f"    {self.lost.get(stream, 0):3d} lost  {stream}")
        # Subscribes younger than IN_FLIGHT_S may still be waiting for their Ack
        subscribes = len(self.subscribe_times)
        young = sum(1 for at in self.subscribe_times if time.monotonic() - at <= IN_FLIGHT_S)
        acks = sum(service.acks + service.nacks for service in self.services.values())
        ack_gaps = sum(count for stream, count in self.lost.items() if "SubscribeAcks" in stream)
        no_ack = max(0, subscribes - acks - ack_gaps - young)
        print("  laptop -> ZECU:")
        print(f"    {no_ack:3d} lost  Subscribe ({subscribes} sent, {acks} Acks received, "
              f"{ack_gaps} Acks lost on the way back)")
        lost_requests = [item for item in self.unanswered if item[0] not in self.late]
        print(f"  REQUEST without RESPONSE: {len(lost_requests)} lost, {len(self.late)} answered late")
        for session, method, sent in self.unanswered:
            if session in self.late:
                print(f"    session 0x{session:04X} method 0x{method:04X} at {sent:.3f} s: RESPONSE came after "
                      f"{self.late[session]:.3f} s")
            else:
                print(f"    session 0x{session:04X} method 0x{method:04X} at {sent:.3f} s: find 'session=0x{session:04X}' "
                      f"with client=0x{CLIENT_ID:04X} in the ZECU log. RX line there = RESPONSE lost (ZECU -> laptop), "
                      f"no RX line = REQUEST lost (laptop -> ZECU)")
        total = sum(self.lost.values()) + no_ack + len(lost_requests)
        print(f"===== {'NO DATAGRAM LOST' if total == 0 else f'{total} DATAGRAM(S) LOST'} =====")

    def has_event(self, event, value=None, since=0.0):
        return any(t >= since and e == event and value in (None, v) for t, e, v in self.events)


# --------------------------------------------------------------------------------------------------------------------
# Test
# --------------------------------------------------------------------------------------------------------------------
def run_checks(ccu):
    """Run steps 1..9 in order, return [(name, passed)] (stops when the next steps make no sense)."""
    results = []

    def check(name, is_ok, hint=""):
        results.append((name, is_ok))
        print(f"  {'[PASS]' if is_ok else '[FAIL]'} {name}{'' if is_ok or not hint else ' -> ' + hint}", flush=True)
        return is_ok

    def step(text):
        print(f"\n{text}", flush=True)

    light, distance = ccu.services[LIGHT], ccu.services[DISTANCE]
    services = (light, distance)

    step("Step 1: find the services")
    # Find is repeated with a doubling delay, like the Repetition Phase, only for services not offered yet
    for delay in (0.5, 1.0, 2.0, 4.0):
        for service in services:
            if service.endpoint is None:
                ccu.send_find(service)
        if ccu.run(delay, lambda: all(service.endpoint for service in services)):
            break
    for service in services:
        check(f"1. Offer of {service.name} received", service.endpoint is not None,
              "ping the ZECU, ZECU log shows SETUP PASSED, cable, Windows Firewall (allow python UDP on this network)")
    if not all(is_ok for _, is_ok in results):
        return results

    step("Step 2: subscribe to both services")
    for service in services:
        service.is_subscribing = True
        ccu.send_subscribe(service)
    ccu.run(2.0, lambda: all(service.acks or service.nacks for service in services))
    for service in services:
        check(f"2. SubscribeAck of {service.name} received", service.acks > 0 and service.nacks == 0,
              "see the SD lines of the ZECU log")
    if not all(is_ok for _, is_ok in results):
        return results

    step("Step 3: Light sends its current value")
    ccu.run(1.0, lambda: ccu.has_event(EVENT_BRIGHTNESS))
    check("3. Light: initial event of the field", ccu.has_event(EVENT_BRIGHTNESS))

    def set_brightness():
        """Change the value; return (level, was the RESPONSE right, did the event with the new value arrive)."""
        # Always a real change of the value the ZECU reported, or it sends no event (update on change)
        level = 40 if ccu.brightness == 80 else 80
        if light.endpoint is None:
            return level, False, False
        asked = time.monotonic()
        answer = ccu.call(light, METHOD_SET, bytes([level]))
        is_notified = ccu.run(1.0, lambda: ccu.has_event(EVENT_BRIGHTNESS, level, asked))
        return level, answer == (0, bytes([level])), is_notified

    step("Steps 4 and 5: change the brightness")
    level, is_answered, is_notified = set_brightness()
    check(f"4. Light: SetBrightness({level}) answered", is_answered)
    check(f"5. Light: event 0x8001 = {level} after the change", is_notified)

    step("Step 6: wait for the cyclic event")
    check("6. Distance: cyclic event 0x8002", ccu.run(3.0, lambda: ccu.has_event(EVENT_DISTANCE)))

    step(f"Step 7: wait longer than one TTL ({SUBSCRIBE_TTL_S} s), the subscriptions are renewed on every Offer")
    # Longer than one TTL: events after this time prove that the subscription was renewed
    ccu.run(SUBSCRIBE_TTL_S + 1.0)
    renewed = time.monotonic()
    check("7. Subscriptions renewed past their TTL",
          ccu.run(3.0, lambda: ccu.has_event(EVENT_DISTANCE, since=renewed)) and not (light.nacks or distance.nacks))

    step("Step 8: stop Distance only")
    # Stop one service only: the other one must not notice
    distance.is_subscribing = False
    ccu.send_subscribe(distance, ttl=0)
    ccu.run(0.3)  # An event may already be on its way
    stopped = time.monotonic()
    ccu.run(EVENT_SILENCE_S)
    check("8. Distance: no event after StopSubscribe", not ccu.has_event(EVENT_DISTANCE, since=stopped))
    level, is_answered, is_notified = set_brightness()
    check(f"8. Light: SetBrightness({level}) still answered", is_answered, "see LOSS REPORT")
    check(f"8. Light: event 0x8001 = {level} still sent", is_notified, "see LOSS REPORT")

    step(f"Step 9: {PROBE_COUNT} x GetBrightness, {PROBE_PERIOD_S} s apart: every REQUEST needs its RESPONSE")
    answered, slowest = 0, 0.0
    for _ in range(PROBE_COUNT if light.endpoint else 0):
        asked = time.monotonic()
        if ccu.call(light, METHOD_GET) is not None:
            answered += 1
            slowest = max(slowest, time.monotonic() - asked)
        ccu.run(max(0.0, asked + PROBE_PERIOD_S - time.monotonic()))
    check(f"9. Light: {answered}/{PROBE_COUNT} GetBrightness answered, slowest {slowest * 1000:.0f} ms",
          answered == PROBE_COUNT, "see LOSS REPORT")

    light.is_subscribing = False
    ccu.send_subscribe(light, ttl=0)
    return results


def monitor(ccu):
    """Subscribe to both services again and print everything until Ctrl+C."""
    print("\nMonitoring, Ctrl+C to stop. Try: unplug the cable, reset the ZECU.", flush=True)
    for service in ccu.services.values():
        service.is_subscribing = True  # The next Offer sends the Subscribe
    try:
        while True:
            ccu.run(3600.0)
    except KeyboardInterrupt:
        print()


def main():
    parser = argparse.ArgumentParser(description="SOME/IP-SD test client (CCU) for the ZECU")
    parser.add_argument("--ip", default="10.0.0.10", help="IP of the laptop Ethernet adapter (default %(default)s)")
    parser.add_argument("--port", type=int, default=30501, help="UDP port that receives the events (default %(default)s)")
    parser.add_argument("--instance", type=int, choices=(1, 2), default=1,
                        help="ECU to test: 1 front, 2 back (default %(default)s)")
    parser.add_argument("--monitor", action="store_true", help="after the checks keep running until Ctrl+C")
    args = parser.parse_args()

    try:
        ccu = Ccu(args.ip, args.port, args.instance)
    except OSError as error:
        print(f"Cannot open the sockets on {args.ip}: {error}\n"
              f"Set the Ethernet adapter to {args.ip} / 255.255.255.0, plug the cable, and stop other programs "
              f"that use UDP {SD_PORT} or {args.port}.")
        return 2

    results = run_checks(ccu)
    failed = sum(not is_ok for _, is_ok in results)
    print("\n===== SUMMARY =====")
    for name, is_ok in results:
        print(f"  {'[PASS]' if is_ok else '[FAIL]'} {name}")
    print(f"===== {'ALL PASSED' if failed == 0 else f'{failed} CHECK(S) FAILED'} ({len(results) - failed}/{len(results)}) =====")
    ccu.loss_report()
    if args.monitor:
        monitor(ccu)
        ccu.loss_report()  # Again, with everything seen while monitoring
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
