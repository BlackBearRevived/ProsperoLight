# ps5-native-app-boilerplate - paired host tls.
# Copyright (C) 2026 ProsperoLight contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Exercise the PS5 NVHTTP trust boundary against a local TLS endpoint."""
import hashlib
import http.server
from pathlib import Path
import ssl
import subprocess
import sys
import tempfile
import threading


class Handler(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        self.server.requests += 1
        self.send_response(200)
        self.send_header("Content-Length", "2")
        self.end_headers()
        self.wfile.write(b"ok")

    def log_message(self, *_):
        pass


def main(binary, root):
    with http.server.HTTPServer(("127.0.0.1", 0), Handler) as server:
        server.requests = 0
        port = server.server_port

        def client(command, argument):
            subprocess.run([binary, root, str(port), command, argument], check=True, timeout=10)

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
            transcript = bytes([1]) + bytes(15) + bytes([3, 4, 5, 2]) + bytes(15)
            for algorithm in (hashlib.sha1, hashlib.sha256):
                client("proof", algorithm(transcript).hexdigest())
        finally:
            server.shutdown()
            worker.join()


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as directory:
        main(sys.argv[1], Path(directory))
