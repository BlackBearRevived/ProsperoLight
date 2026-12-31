# ps5-native-app-boilerplate - paired host tls.
# Copyright (C) 2026 ProsperoLight contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Exercise the PS5 NVHTTP trust boundary against a local TLS endpoint."""
import hashlib
import http.server
from pathlib import Path
import socket
import ssl
import subprocess
import sys
import tempfile
import threading
import time
import time
from urllib.parse import parse_qs, quote, urlsplit


class Handler(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        self.server.requests += 1
        self.server.host = self.headers["Host"]
        self.send_response(200)
        self.send_header("Content-Length", "2")
        self.end_headers()
        self.wfile.write(b"ok")

    def log_message(self, *_):
        pass


class BitrateHandler(Handler):
    """Vibepollo's runtime bitrate calls, or a host that has neither."""

    def do_GET(self):
        request = urlsplit(self.path)
        self.server.paths.append(self.path)
        if not self.server.offered:
            body, kind = b'<root status_code="404"/>', "application/xml"
        elif request.path == "/api/abr/capabilities":
            body = b'{"supported":false,"version":1,"features":["runtime_bitrate"]}'
            kind = "application/json"
        else:
            applied = min(int(parse_qs(request.query)["bitrate"][0]), 500000)
            body = f'<root status_code="200"><bitrate>{applied}</bitrate></root>'.encode()
            kind = "application/xml"
        self.send_response(200 if self.server.offered else 404)
        self.send_header("Content-Type", kind)
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)


class IPv6Server(http.server.HTTPServer):
    address_family = socket.AF_INET6


def has_ipv6():
    try:
        with socket.socket(socket.AF_INET6) as probe:
            probe.bind(("::1", 0))
        return True
    except OSError:
        return False


class PairingHandler(Handler):
    def do_GET(self):
        self.server.paths.append(self.path)
        body = f'<root status_code="{self.server.xml_status}"/>'.encode()
        self.send_response(self.server.http_status)
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)


def openssl(*arguments, data=b""):
    return subprocess.run(["openssl", *map(str, arguments)], input=data, check=True,
                          capture_output=True).stdout


def aes(key, data, decrypt=False):
    return openssl("enc", "-aes-128-ecb", "-nopad", "-K", key[:16].hex(),
                   *(["-d"] if decrypt else []), data=data)


def certificate_signature(pem):
    return openssl("x509", "-outform", "DER", data=pem)[-256:]  # RSA-2048


class ApolloHandler(Handler):
    """Pairing as in Apollo's src/nvhttp.cpp: phases, one-time PINs, no /unpair."""

    def reply(self, fields="", status=200, message=None, http_status=200):
        attributes = f'status_code="{status}"'
        if message:
            attributes += f' status_message="{message}"'
        body = f"<root {attributes}>{fields}</root>".encode()
        self.send_response(http_status)
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def fail(self, message):
        self.server.host["session"] = None
        self.reply("<paired>0</paired>", 400, message)

    def do_GET(self):
        host = self.server.host
        request = urlsplit(self.path)
        query = {key: value[0] for key, value in parse_qs(request.query).items()}
        if request.path == "/serverinfo":
            return self.reply("<currentgame>0</currentgame><PairStatus>0</PairStatus>"
                              "<appversion>7.1.431.-1</appversion>"
                              "<state>SUNSHINE_SERVER_FREE</state>"
                              f"<HttpsPort>{host['https_port']}</HttpsPort>{host['extra']}")
        if request.path != "/pair":
            return self.reply(status=404, http_status=404)
        if query.get("phrase") == "pairchallenge":
            return self.reply("<paired>1</paired>")
        session = host["session"]
        if query.get("phrase") == "getservercert":
            session = host["session"] = session or {"phase": "none"}
            session["client"] = bytes.fromhex(query["clientcert"])
            pin, message = host["typed_pin"], None
            proof = query.get("otpauth")
            host["proofs"].append(proof)
            if proof is not None:
                expected = (host["pin"] + query["salt"] + host["passphrase"]).encode()
                if not host["pin"]:
                    message = "OTP auth not available."
                matches = host["pin"] and proof == hashlib.sha256(expected).hexdigest().upper()
                pin = host["pin"] if matches else "not the PIN"
                if matches:
                    host["pin"] = ""  # spent, even when the phase below is refused
            if session["phase"] != "none":
                return self.fail("Out of order call to getservercert")
            session["phase"] = "getservercert"
            session["key"] = hashlib.sha256(bytes.fromhex(query["salt"]) + pin.encode()).digest()
            return self.reply(f"<paired>1</paired><plaincert>{host['cert'].hex()}</plaincert>",
                              message=message)
        if session is None:
            return self.reply(status=400, message="Invalid uniqueid")
        for phase, after in (("clientchallenge", "getservercert"),
                             ("serverchallengeresp", "clientchallenge"),
                             ("clientpairingsecret", "serverchallengeresp")):
            if phase in query:
                if session["phase"] != after:
                    return self.fail("Out of order call to " + phase)
                session["phase"] = phase
                return getattr(self, phase)(session, bytes.fromhex(query[phase]))
        return self.reply(status=404, message="Invalid pairing request")

    def clientchallenge(self, session, data):
        session["secret"], session["challenge"] = b"s" * 16, b"c" * 16
        proof = hashlib.sha256(aes(session["key"], data, True) +
                               certificate_signature(self.server.host["cert"]) +
                               session["secret"]).digest()
        response = aes(session["key"], proof + session["challenge"])
        self.reply(f"<paired>1</paired><challengeresponse>{response.hex()}</challengeresponse>")

    def serverchallengeresp(self, session, data):
        session["hash"] = aes(session["key"], data, True)
        signature = openssl("dgst", "-sha256", "-sign", self.server.host["key"],
                            data=session["secret"])
        self.reply("<paired>1</paired>"
                   f"<pairingsecret>{(session['secret'] + signature).hex()}</pairingsecret>")

    def clientpairingsecret(self, session, data):
        expected = hashlib.sha256(session["challenge"] + certificate_signature(session["client"]) +
                                  data[:16]).digest()
        self.server.host["session"] = None
        self.reply(f"<paired>{int(session['hash'] == expected)}</paired>")


def one_time_pins(binary, root, certificate, key):
    """The whole handshake against a host that behaves like Apollo."""
    not_ready = "No one-time PIN is ready. Create one in Apollo first."
    apollo = "<Permission>0</Permission>"
    host = {"cert": certificate.read_bytes(), "key": key, "session": None, "extra": apollo,
            "pin": "", "passphrase": "Couch2Play", "typed_pin": "", "proofs": []}
    with http.server.HTTPServer(("127.0.0.1", 0), ApolloHandler) as plain, \
            http.server.HTTPServer(("127.0.0.1", 0), ApolloHandler) as secure:
        context = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
        context.load_cert_chain(certificate, key)
        context.load_verify_locations(cafile=root / "cert.pem")
        context.verify_mode = ssl.CERT_REQUIRED
        secure.socket = context.wrap_socket(secure.socket, server_side=True)
        plain.host = secure.host = host
        host["https_port"] = secure.server_port
        threads = [threading.Thread(target=each.serve_forever, daemon=True)
                   for each in (plain, secure)]
        for thread in threads:
            thread.start()

        def pair(argument, offered=True):
            for pin in root.glob("host-*.pem"):  # as if never paired
                pin.unlink()
            result = subprocess.run([binary, root, str(plain.server_port), "handshake", argument],
                                    check=True, timeout=20, capture_output=True, text=True)
            output = result.stdout + result.stderr
            secrets = [value for value in argument.split(":")[1:] + host["proofs"][-1:] if value]
            assert not any(value in output for value in secrets), "a secret was logged"
            assert f"one-time={int(offered)}\n" in result.stdout
            return result.stdout.splitlines()[-1]

        try:
            assert pair("4827:Couch2Play") == not_ready
            host["pin"] = "4827"
            assert pair("4827:couch2play") == "The PIN or passphrase did not match."
            assert pair("4828:Couch2Play") == "The PIN or passphrase did not match."
            # The PIN is still good, and the failed attempts must not have spoiled it.
            assert host["pin"] == "4827"
            assert pair("4827:Couch2Play") == "paired"
            assert host["pin"] == "" and list(root.glob("host-*.pem"))
            assert pair("4827:Couch2Play") == not_ready
            # A PIN typed on the PC: a wrong one is reported, the next attempt works.
            host["typed_pin"] = "1111"
            assert "Check the PIN and PC" in pair("2222")
            assert pair("1111") == "paired"
            assert host["proofs"][-1] is None
            # Vibepollo has no page that creates a PIN, Sunshine no one-time PINs.
            host["extra"] = apollo + "<FrameLimiterSupported>0</FrameLimiterSupported>"
            assert pair("1111", offered=False) == "paired"
            host["extra"] = ""
            assert pair("1111", offered=False) == "paired"
        finally:
            for each in (plain, secure):
                each.shutdown()
            for thread in threads:
                thread.join()


class ClipboardHandler(Handler):
    """POST /actions/clipboard as Apollo answers it: a status, often without a length."""

    def do_POST(self):
        self.server.posts.append((self.path, dict(self.headers),
                                  self.rfile.read(int(self.headers["Content-Length"]))))
        if self.server.answer is None:
            return self.close_connection  # hangs up without an answer
        self.send_response(self.server.answer)
        self.end_headers()


def clipboard(binary, root, certificate, context):
    """The text arrives whole, each refusal is told apart, and nothing logs the text."""
    text = "Pässwörd €😀 & 100%\\ " * 90
    source = root / "text"
    source.write_bytes(text.encode())
    with http.server.HTTPServer(("127.0.0.1", 0), ClipboardHandler) as server:
        server.socket = context.wrap_socket(server.socket, server_side=True)
        server.posts = []
        thread = threading.Thread(target=server.serve_forever, daemon=True)
        thread.start()
        try:
            subprocess.run([binary, root, str(server.server_port), "save", certificate],
                           check=True, timeout=10)
            # GS_OK, GS_NOT_AUTHORIZED, GS_WRONG_STATE, GS_HTTP_NOT_FOUND, GS_FAILED, GS_IO_ERROR
            for answer, expected in ((200, 0), (401, -11), (403, -4), (404, -12), (500, -1),
                                     (400, -1), (None, -5)):
                server.answer = answer
                ran = subprocess.run([binary, root, str(server.server_port), "clipboard", source],
                                     check=True, timeout=10, capture_output=True, text=True)
                output = ran.stdout + ran.stderr
                assert f"result={expected}\n" in output, (answer, output)
                assert "swörd" not in output, "the text was logged"
                path, headers, body = server.posts.pop()
                assert path == "/actions/clipboard?type=text" and not server.posts
                assert body == text.encode()
                assert headers["Content-Type"].startswith("text/plain")
        finally:
            server.shutdown()
            thread.join()


class SleepHandler(ApolloHandler):
    """Vibepollo's power actions, as in its src/power_action.cpp."""

    def flags(self):
        host = self.server.host
        return (f"<PowerActionVersion>1</PowerActionVersion>"
                f"<SleepSupported>{host['supported']}</SleepSupported>"
                f"<SleepAllowed>{host['allowed']}</SleepAllowed>")

    def do_GET(self):
        host = self.server.host
        path = urlsplit(self.path).path
        secure = self.server is host["secure"]
        if path == "/serverinfo":
            state = "BUSY" if host["app"] else "FREE"
            return self.reply(f"<currentgame>{host['app']}</currentgame>"
                              f"<PairStatus>{int(secure)}</PairStatus>"
                              "<appversion>7.1.431.-1</appversion>"
                              f"<state>SUNSHINE_SERVER_{state}</state>"
                              f"<HttpsPort>{host['https_port']}</HttpsPort>"
                              + (self.flags() if secure and host["version"] else ""))
        host["log"].append(path)
        if path == "/cancel":
            host["app"] = 0
            return self.reply("<cancel>1</cancel>")
        if path != "/power-actions/v1" or not host["version"]:
            return self.reply(status=404, http_status=404)
        host["busy"] = max(host["busy"] - 1, -1)  # a stream that is still closing
        available = host["supported"] and host["allowed"] and not host["app"] and host["busy"] < 0
        host["token"] = f"token-{len(host['log'])}" if available else ""
        self.reply(f"{self.flags()}<SleepAvailable>{int(available)}</SleepAvailable>"
                   f"<SleepToken>{host['token']}</SleepToken>")

    def do_POST(self):
        host = self.server.host
        host["log"].append("POST")
        assert self.path == "/power-actions/v1/sleep?token=" + host["token"] and host["token"]
        assert self.headers["Content-Length"] == "0" and self.headers["Origin"] is None
        if host["answer"] is None:  # asleep before the answer was out
            return self.connection.shutdown(socket.SHUT_RDWR)
        self.reply(status=host["answer"], http_status=host["answer"])


def sleep_requests(binary, root, certificate, key):
    """One confirmation sends at most one request, and quits only the app agreed on."""
    ask, post = "/power-actions/v1", "POST"
    accepted, unanswered, not_allowed, not_supported, busy = range(5)
    with http.server.HTTPServer(("127.0.0.1", 0), SleepHandler) as plain, \
            http.server.HTTPServer(("127.0.0.1", 0), SleepHandler) as secure:
        context = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
        context.load_cert_chain(certificate, key)
        context.load_verify_locations(cafile=root / "cert.pem")
        context.verify_mode = ssl.CERT_REQUIRED
        secure.socket = context.wrap_socket(secure.socket, server_side=True)
        threads = [threading.Thread(target=each.serve_forever, daemon=True)
                   for each in (plain, secure)]
        for thread in threads:
            thread.start()

        def check(offered, result, log, confirmed=0, **changes):
            host = {"secure": secure, "https_port": secure.server_port, "version": 1,
                    "supported": 1, "allowed": 1, "app": 0, "busy": 0, "answer": 202,
                    "token": "", "log": [], **changes}
            plain.host = secure.host = host
            run = subprocess.run([binary, root, str(plain.server_port), "sleep", str(confirmed)],
                                 check=True, timeout=20, capture_output=True, text=True)
            assert run.stdout.splitlines()[-1] == f"offered={offered} result={result}", run.stdout
            assert host["log"] == log, host["log"]
            assert "token-" not in run.stdout + run.stderr, "a token was logged"

        try:
            subprocess.run([binary, root, str(plain.server_port), "save", certificate],
                           check=True, timeout=10)
            check(7, accepted, [ask, post])
            check(7, unanswered, [ask, post], answer=None)
            check(7, not_allowed, [ask, post], answer=403)
            check(7, busy, [ask, post], answer=409)
            check(7, not_supported, [ask, post], answer=501)
            check(3, not_allowed, [ask], allowed=0)
            check(5, not_supported, [ask], supported=0)
            check(0, not_supported, [ask], version=0)  # Sunshine
            check(7, busy, [ask], busy=1)
            check(7, busy, [], app=7)  # started after the question
            check(7, busy, [], app=7, confirmed=8)
            check(7, accepted, ["/cancel", ask, ask, post], app=7, confirmed=7, busy=1)
        finally:
            for each in (plain, secure):
                each.shutdown()
            for thread in threads:
                thread.join()


class ProbeHandler(SleepHandler):
    """Vibepollo's network test, as in its src/nvhttp.cpp and src/pyrowave_udp_probe.h."""

    def flags(self):
        host = self.server.host
        return ("<PyroWaveUdpProbeVersion>1</PyroWaveUdpProbeVersion>"
                "<PyroWaveUdpHandshakeVersion>1</PyroWaveUdpHandshakeVersion>"
                f"<PyroWaveUdpProbeBurstVersion>{host['bursts']}</PyroWaveUdpProbeBurstVersion>"
                "<PyroWaveHostLinkMbps>2500</PyroWaveHostLinkMbps>")

    def do_GET(self):
        host = self.server.host
        url = urlsplit(self.path)
        if url.path != "/pyrowave-udp-probe":
            return super().do_GET()
        query = {name: value[0] for name, value in parse_qs(url.query).items()}
        host["log"].append(query)
        token = query["token"].encode()
        assert len(token) == 32 and set(token) <= set(b"0123456789abcdef")
        assert query["handshake"] == "1" and int(query["port"]) >= 1024
        if host["status"] != 200:
            return self.reply(status=host["status"], http_status=host["status"])
        with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as sender:
            sender.bind(("127.0.0.1", 0))
            sender.settimeout(1.5)
            console = ("127.0.0.1", int(query["port"]))
            sender.sendto(token, console)  # a warm-up, never measured
            self.wfile.write(b"HTTP/1.1 200 OK\r\nContent-Type: application/xml\r\n"
                             b"Connection: close\r\nX-PyroWave-Udp-Port: %d\r\n\r\n"
                             % sender.getsockname()[1])
            self.wfile.flush()
            hello, source = sender.recvfrom(64)
            assert hello == token and source == console
            if host["blocked"]:
                body = '<root status_code="500" status_message="no handshake"/>'
            else:
                size, kbps = int(query["packetsize"]), int(query["kbps"])
                expected = kbps * 2000 // (8 * (size + 134))
                numbers = [n for n in range(expected) if n % 10 != 3]  # every tenth is lost
                numbers[0], numbers[1] = numbers[1], numbers[0]
                sender.sendto(b"0" * 32 + bytes(size + 16), source)  # another probe's
                for number in numbers + numbers[:5]:  # and some arrive twice
                    sender.sendto(token + number.to_bytes(4, "big") + bytes(size + 12), source)
                    time.sleep(0.0005)
                body = (f'<root status_code="200"><expected>{expected}</expected>'
                        f"<sent>{expected}</sent><elapsedMs>2000.12</elapsedMs></root>")
            self.wfile.write(b'<?xml version="1.0" encoding="utf-8"?>\n' + body.encode())
            self.close_connection = True


def network_probes(binary, root, certificate, key):
    done, _, _, blocked, busy, refused = range(6)
    with http.server.HTTPServer(("127.0.0.1", 0), ProbeHandler) as plain, \
            http.server.HTTPServer(("127.0.0.1", 0), ProbeHandler) as secure:
        context = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
        context.load_cert_chain(certificate, key)
        context.load_verify_locations(cafile=root / "cert.pem")
        context.verify_mode = ssl.CERT_REQUIRED
        secure.socket = context.wrap_socket(secure.socket, server_side=True)
        threads = [threading.Thread(target=each.serve_forever, daemon=True)
                   for each in (plain, secure)]
        for thread in threads:
            thread.start()

        def check(request, expected, **changes):
            host = {"secure": secure, "https_port": secure.server_port, "version": 1, "app": 0,
                    "bursts": 1, "status": 200, "blocked": False, "log": [], **changes}
            plain.host = secure.host = host
            run = subprocess.run([binary, root, str(plain.server_port), "probe", request],
                                 check=True, timeout=20, capture_output=True, text=True)
            assert run.stdout.splitlines()[-1] == expected, run.stdout
            assert len(host["log"]) == 1
            assert host["log"][0]["token"] not in run.stdout + run.stderr, "the token was logged"
            return host["log"][0]

        try:
            subprocess.run([binary, root, str(plain.server_port), "save", certificate],
                           check=True, timeout=10)
            total = 6000 * 2000 // (8 * 1526)
            lost = len(range(3, total, 10))
            query = check("6000 1392 0 0", f"offered=1 link=2500 outcome={done} "
                          f"sent={total}/{total} received={total - lost}")
            assert "fps" not in query and "pacekbps" not in query
            query = check("6000 1392 120 800000", f"offered=1 link=2500 outcome={done} "
                          f"sent={total}/{total} received={total - lost}")
            assert query["fps"] == "120" and query["pacekbps"] == "800000"
            nothing = "sent=0/0 received=0"
            check("6000 1392 0 0", f"offered=1 link=2500 outcome={blocked} {nothing}", blocked=True)
            check("6000 1392 0 0", f"offered=1 link=2500 outcome={busy} {nothing}", status=400)
            check("6000 1392 0 0", f"offered=0 link=2500 outcome={refused} {nothing}", status=404,
                  bursts=0)
        finally:
            for each in (plain, secure):
                each.shutdown()
            for thread in threads:
                thread.join()


def main(binary, root):
    with http.server.HTTPServer(("127.0.0.1", 0), Handler) as server:
        server.requests = 0
        port = server.server_port

        def client(command, argument, endpoint=port):
            subprocess.run([binary, root, str(endpoint), command, argument], check=True, timeout=10)

        transcript = bytes([1]) + bytes(15) + bytes([3, 4, 5, 2]) + bytes(15)
        # This first client process creates the same persistent identity used by the PS5.
        client("proof", hashlib.sha256(transcript).hexdigest())
        # Each user generates a distinct identity, stable across subsequent launches.
        def profile_id(name):
            return subprocess.check_output([binary, root / name, str(port), "private", "-"],
                                           timeout=10).splitlines()[-1]

        first = profile_id("first")
        assert first == profile_id("first") and first != profile_id("second")
        certs = []
        for name in ("first", "second"):
            cert, key = root / (name + ".pem"), root / (name + ".key")
            subprocess.run(["openssl", "req", "-new", "-x509", "-newkey", "rsa:2048",
                            "-nodes", "-subj", "/CN=Sunshine", "-days", "1", "-keyout",
                            key, "-out", cert], check=True, capture_output=True)
            certs.append(cert)
            if name == "first":
                ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
                ctx.load_cert_chain(cert, key)
                ctx.load_verify_locations(cafile=root / "cert.pem")
                ctx.verify_mode = ssl.CERT_REQUIRED
                server.socket = ctx.wrap_socket(server.socket, server_side=True)

        worker = threading.Thread(target=server.serve_forever, daemon=True)
        worker.start()
        try:
            client("get", "missing")
            client("save", certs[0])
            client("get", "trusted")  # a fresh client process loads the pin
            client("save", certs[1])
            client("get", "changed")
            assert server.requests == 1
            # A PC at a new address is the saved one only with its certificate.
            client("claim-other", certs[1])
            client("claim-same", certs[0])
            assert server.requests == 2
            client("get", "trusted")  # the pairing works at the new address
            client("claim-pinned", certs[1])  # paired here as another PC
            assert server.requests == 3
            if has_ipv6():
                with IPv6Server(("::1", 0), Handler) as six:
                    six.requests = 0
                    six.socket = ctx.wrap_socket(six.socket, server_side=True)
                    thread = threading.Thread(target=six.serve_forever, daemon=True)
                    thread.start()
                    try:
                        client("ipv6", certs[0], six.server_port)
                        assert six.host == f"[::1]:{six.server_port}"
                    finally:
                        six.shutdown()
                        thread.join()
            else:
                print("IPv6 TLS request SKIPPED: this machine has no IPv6 loopback")
            client("save", certs[0])
            identity = [(root / name).read_bytes() for name in ("cert.pem", "key.pem")]
            with http.server.HTTPServer(("127.0.0.1", 0), PairingHandler) as other:
                other.paths = []
                thread = threading.Thread(target=other.serve_forever, daemon=True)
                thread.start()
                try:
                    other.http_status = other.xml_status = 403
                    for name in ("PS5-3F9A", "Den_2 - TV", "A" + " " * 30 + "Z"):
                        client("pair", name, other.server_port)
                        # The rejected input in the client must never reach the host.
                        # Two phases out of order clear a session left by a failed attempt.
                        assert ["serverchallengeresp=" in other.paths[0],
                                "clientchallenge=" in other.paths[1],
                                len(other.paths)] == [True, True, 3]
                        request = urlsplit(other.paths.pop())
                        other.paths.clear()
                        assert request.path == "/pair"
                        fields = parse_qs(request.query, keep_blank_values=True)
                        assert fields["phrase"] == ["getservercert"]
                        assert fields["uniqueid"] == ["0123456789ABCDEF"]
                        assert fields["devicename"] == [name]
                        assert "devicename=" + quote(name) in request.query.split("&")
                        assert bytes.fromhex(fields["clientcert"][0]) == identity[0].ljust(4095, b"\n")
                    subprocess.run([binary, root / "first", str(other.server_port),
                                    "private-pair", "Player A"], check=True, timeout=10)
                    assert len(other.paths) == 3
                    fields = parse_qs(urlsplit(other.paths.pop()).query)
                    other.paths.clear()
                    assert fields["uniqueid"] == [first.decode()]
                    assert fields["devicename"] == ["Player A"]
                    for http_status, xml_status, outcome in (
                            (500, 500, "reject"), (404, 404, "forget"),
                            (200, 404, "forget"), (200, 200, "forget")):
                        other.http_status, other.xml_status = http_status, xml_status
                        client("save", certs[1], other.server_port)
                        client("unpair", outcome, other.server_port)
                        assert len(other.paths) == 1
                        request = urlsplit(other.paths.pop())
                        assert request.path == "/unpair"
                        assert "devicename" not in parse_qs(request.query, keep_blank_values=True)
                        client("get", "trusted")  # new process, untouched PC and identity
                        assert identity == [(root / name).read_bytes()
                                            for name in ("cert.pem", "key.pem")]
                finally:
                    other.shutdown()
                    thread.join()
            clipboard(binary, root, certs[0], ctx)
            with http.server.HTTPServer(("127.0.0.1", 0), BitrateHandler) as pc:
                pc.socket = ctx.wrap_socket(pc.socket, server_side=True)
                thread = threading.Thread(target=pc.serve_forever, daemon=True)
                thread.start()
                try:
                    client("save", certs[0], pc.server_port)
                    pc.offered, pc.paths = True, []
                    client("bitrate", "offered 80000 80000", pc.server_port)
                    assert pc.paths[:2] == ["/api/abr/capabilities", "/bitrate?bitrate=80000"]
                    client("bitrate", "offered 600000 500000", pc.server_port)
                    pc.offered = False
                    client("bitrate", "missing 80000 0", pc.server_port)
                finally:
                    pc.shutdown()
                    thread.join()
            one_time_pins(binary, root, certs[0], root / "first.key")
            sleep_requests(binary, root, certs[0], root / "first.key")
            network_probes(binary, root, certs[0], root / "first.key")
            for algorithm in (hashlib.sha1, hashlib.sha256):
                client("proof", algorithm(transcript).hexdigest())
        finally:
            server.shutdown()
            worker.join()


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as directory:
        main(sys.argv[1], Path(directory))
