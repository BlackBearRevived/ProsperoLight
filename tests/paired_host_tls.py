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
                        assert len(other.paths) == 1
                        request = urlsplit(other.paths.pop())
                        assert request.path == "/pair"
                        fields = parse_qs(request.query, keep_blank_values=True)
                        assert fields["phrase"] == ["getservercert"]
                        assert fields["uniqueid"] == ["0123456789ABCDEF"]
                        assert fields["devicename"] == [name]
                        assert "devicename=" + quote(name) in request.query.split("&")
                        assert bytes.fromhex(fields["clientcert"][0]) == identity[0].ljust(4095, b"\n")
                    subprocess.run([binary, root / "first", str(other.server_port),
                                    "private-pair", "Player A"], check=True, timeout=10)
                    assert len(other.paths) == 1
                    fields = parse_qs(urlsplit(other.paths.pop()).query)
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
            for algorithm in (hashlib.sha1, hashlib.sha256):
                client("proof", algorithm(transcript).hexdigest())
        finally:
            server.shutdown()
            worker.join()


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as directory:
        main(sys.argv[1], Path(directory))
