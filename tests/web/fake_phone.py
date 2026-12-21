# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Michele Brami

# REQ-SEC-001, REQ-SEC-002: stand-in for the phone: the page over TLS and the WebSocket at /ws,
# with replies chosen by the test.
import base64
import hashlib
import http.server
import os
import socket
import socketserver
import ssl
import struct
import subprocess
import threading

POLICY = "default-src 'self'"
WEB = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "web")
FILES = {
    "/": ("index.html", "text/html; charset=utf-8"),
    "/style.css": ("style.css", "text/css"),
    "/app.js": ("app.js", "text/javascript"),
}


def make_certificate(folder):
    key, cert = os.path.join(folder, "key.pem"), os.path.join(folder, "cert.pem")
    subprocess.run(["openssl", "req", "-x509", "-newkey", "ec", "-pkeyopt",
                    "ec_paramgen_curve:P-256", "-nodes", "-days", "1", "-subj", "/CN=127.0.0.1",
                    "-keyout", key, "-out", cert], check=True, capture_output=True)
    return cert, key


class Connection:
    def __init__(self, sock):
        self.sock = sock
        self.messages = []
        self.closed = False
        self.changed = threading.Condition()
        self.lock = threading.Lock()

    def _write(self, opcode, data):
        n = len(data)
        if n < 126:
            head = bytes([0x80 | opcode, n])
        elif n < 65536:
            head = bytes([0x80 | opcode, 126]) + struct.pack(">H", n)
        else:
            head = bytes([0x80 | opcode, 127]) + struct.pack(">Q", n)
        try:
            with self.lock:
                self.sock.sendall(head + data)
        except OSError:
            pass

    def send(self, data):
        self._write(2, data)

    def send_text(self, text):
        self._write(1, text.encode())

    def close(self):
        self._write(8, struct.pack(">H", 1000))

    def drop(self):
        """Cut the connection without a closing handshake, as a network drop does."""
        try:
            self.sock.shutdown(socket.SHUT_RDWR)
        except OSError:
            pass

    def add(self, message):
        with self.changed:
            self.messages.append(message)
            self.changed.notify_all()

    def end(self):
        with self.changed:
            self.closed = True
            self.changed.notify_all()

    def wait(self, predicate, timeout=5.0):
        with self.changed:
            return self.changed.wait_for(lambda: predicate(self), timeout)


class Handler(http.server.BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"

    def log_message(self, *args):
        pass

    def do_GET(self):
        if self.path == "/ws":
            self.websocket()
            return
        entry = FILES.get(self.path)
        body = b""
        if entry:
            # As the phone does: the scripts go out as one file.
            body = b""
            for name in (["protocol.js", "input.js", "app.js"] if entry[0] == "app.js" else [entry[0]]):
                with open(os.path.join(WEB, name), "rb") as handle:
                    body += handle.read()
        self.send_response(200 if entry else 204)
        self.send_header("Content-Security-Policy", POLICY)
        if entry:
            self.send_header("Content-Type", entry[1])
            self.send_header("Cache-Control", "no-store")
            self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def read(self, n):
        data = self.rfile.read(n)
        if len(data) != n:
            raise EOFError
        return data

    def websocket(self):
        accept = base64.b64encode(hashlib.sha1(
            (self.headers["Sec-WebSocket-Key"] + "258EAFA5-E914-47DA-95CA-C5AB0DC85B11")
            .encode()).digest()).decode()
        self.send_response(101)
        self.send_header("Upgrade", "websocket")
        self.send_header("Connection", "Upgrade")
        self.send_header("Sec-WebSocket-Accept", accept)
        self.end_headers()
        self.close_connection = True
        connection = Connection(self.connection)
        self.server.phone.add(connection)
        message = b""
        try:
            while True:
                first, second = self.read(2)
                n = second & 0x7F
                if n == 126:
                    n = struct.unpack(">H", self.read(2))[0]
                elif n == 127:
                    n = struct.unpack(">Q", self.read(8))[0]
                mask = self.read(4)
                data = bytes(c ^ mask[i & 3] for i, c in enumerate(self.read(n)))
                opcode = first & 0x0F
                if opcode == 8:
                    connection.close()
                    break
                if opcode >= 9:
                    continue
                message += data
                if not first & 0x80:
                    continue
                connection.add(message)
                if message[:1] == b"\x01" and len(connection.messages) == 1:
                    self.server.phone.answer(connection)
                message = b""
        except (EOFError, OSError):
            pass
        finally:
            connection.end()


class Server(socketserver.ThreadingMixIn, http.server.HTTPServer):
    daemon_threads = True

    def finish_request(self, request, address):
        try:
            with self.context.wrap_socket(request, server_side=True) as secured:
                super().finish_request(secured, address)
        except OSError:
            pass


class Phone:
    def __init__(self, folder):
        cert, key = make_certificate(folder)
        self.server = Server(("127.0.0.1", 0), Handler)
        self.server.context = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
        self.server.context.load_cert_chain(cert, key)
        self.server.phone = self
        self.url = "https://127.0.0.1:%d/" % self.server.server_address[1]
        self.changed = threading.Condition()
        self.reset()
        threading.Thread(target=self.server.serve_forever, daemon=True).start()

    def reset(self):
        """Default script: every password is accepted."""
        with self.changed:
            self.connections = []
        self.reply = b"\x81\x00"      # None: no answer
        self.close_after_reply = False

    def answer(self, connection):
        if self.reply is not None:
            connection.send(self.reply)
        if self.close_after_reply:
            connection.close()

    def add(self, connection):
        with self.changed:
            self.connections.append(connection)
            self.changed.notify_all()

    def wait_connection(self, count, timeout=5.0):
        with self.changed:
            if not self.changed.wait_for(lambda: len(self.connections) >= count, timeout):
                raise AssertionError("connection %d did not arrive" % count)
            return self.connections[count - 1]

    def stop(self):
        for connection in self.connections:
            connection.drop()
        self.server.shutdown()
        self.server.server_close()
