"""TCP server: one connection ≈ one serial link to the Nextion (nxwright External Debugger / USART bridge)."""
from __future__ import annotations

import argparse
import logging
import socket
import socketserver
import threading
from typing import Type

from .handler import PunrHandler
from .hmi_commands import encode_command
from .protocol import HmiStreamParser

log = logging.getLogger(__name__)


class _ClientHandler(socketserver.BaseRequestHandler):
    handler_factory: PunrHandler | None = None

    def handle(self) -> None:
        punr = self.handler_factory or PunrHandler()
        parser = HmiStreamParser()
        peer = self.client_address[0]
        log.info("client connected %s", peer)
        try:
            for line in punr.model.apply_demo_hmi_state():
                self.request.sendall(encode_command(line))
            while True:
                chunk = self.request.recv(4096)
                if not chunk:
                    break
                for msg in parser.feed(chunk):
                    punr.handle(msg)
                    for line in punr.drain_pending_commands():
                        self.request.sendall(encode_command(line))
        finally:
            log.info("client disconnected %s", peer)


class ThreadedTCPServer(socketserver.ThreadingMixIn, socketserver.TCPServer):
    allow_reuse_address = True
    daemon_threads = True


def serve(host: str, port: int, handler: PunrHandler | None = None) -> None:
    class _Srv(ThreadedTCPServer):
        pass

    _ClientHandler.handler_factory = handler or PunrHandler()

    with _Srv((host, port), _ClientHandler) as srv:
        log.info("PUNR bridge listening on %s:%s", host, port)
        log.info("Point Nextion USART/TCP debug to this host (see host/README.md)")
        try:
            srv.serve_forever()
        except KeyboardInterrupt:
            log.info("shutdown")


def main(argv: list[str] | None = None) -> None:
    parser = argparse.ArgumentParser(description="PUNR HMI protocol TCP bridge (dev MCU)")
    parser.add_argument("--host", default="0.0.0.0")
    parser.add_argument("--port", type=int, default=4242)
    parser.add_argument("-v", action="store_true", help="debug logging")
    args = parser.parse_args(argv)
    logging.basicConfig(
        level=logging.DEBUG if args.v else logging.INFO,
        format="%(asctime)s %(levelname)s %(message)s",
    )
    serve(args.host, args.port)


if __name__ == "__main__":
    main()