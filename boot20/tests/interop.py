import subprocess,sys,struct
from pathlib import Path
sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'tools'))
from boot20 import update_single_slot as update
def checksum(b):
 n=1
 for x in b:n=(n*31+x)&0xffffffff
 return struct.pack('<I',n)
app=bytes([42])+bytes(134)
h=struct.pack('<5I',0x31544f42,407,0x8020000,len(app),1)+checksum(app)+bytes(28)
p=subprocess.Popen([sys.argv[1], '--bridge'],stdin=subprocess.PIPE,stdout=subprocess.PIPE,text=True)
class Port:
    lost = False

    def write(self, b):
        print(b.hex(), file=p.stdin, flush=True)
        self.reply = bytes.fromhex(p.stdout.readline())
        if b[1] == 3 and not self.lost:
            self.lost = True
            self.reply = b""
        return len(b)

    def read(self, n):
        return self.reply


class Bus:
    lost = False
    lost_write = False
    broken = False

    def write(self, addr, words):
        data = struct.pack(">" + str(len(words)) + "H", *words)
        self.cmd = data[1]
        if '--gap' in sys.argv and self.cmd == 3 and not self.broken:
            self.broken = True
            data = data[:7] + bytes([data[7] ^ 1]) + data[8:]
            self.lost_write = self.lost = True
        print("W", addr, data.hex(), file=p.stdin, flush=True)
        if p.stdout.readline().strip() != "OK":
            raise IOError("FC16 failed")
        if self.cmd == 3 and not self.lost_write:
            self.lost_write = True
            raise TimeoutError("lost FC16 acknowledgement")

    def read(self, addr, n):
        print("R", addr, n, file=p.stdin, flush=True)
        reply = bytes.fromhex(p.stdout.readline())
        if self.cmd == 3 and not self.lost:
            self.lost = True
            raise TimeoutError()
        return reply


def bridge(peer):
    while True:
        head = peer.read(7)
        if not head:
            break
        data = head + peer.read(head[6]+2)
        print(data.hex(), file=p.stdin, flush=True)
        reply = bytes.fromhex(p.stdout.readline())
        peer.write(reply[:3])
        peer.flush()
        peer.write(reply[3:])
        peer.flush()
        if head[1] == 6:
            break


from boot20 import ModbusPort
package = h + checksum(h) + bytes(60) + app
if "--tcp" in sys.argv:
    import socket
    import threading
    from boot20.socket_port import SocketPort
    with socket.create_server(("127.0.0.1", 0)) as listener:
        with socket.create_connection(listener.getsockname(), timeout=3) as client:
            conn, _ = listener.accept()
            with conn, conn.makefile("rwb") as peer:
                conn.settimeout(3)
                thread = threading.Thread(target=bridge, args=(peer,), daemon=True)
                thread.start()
                update(SocketPort(client), package)
                thread.join(3)
                if thread.is_alive():
                    raise TimeoutError("TCP test stalled")
else:
    window = 16 if '--window' in sys.argv else 1
    port = ModbusPort(Bus(), 8200, 8330, write_window=window) if "--modbus" in sys.argv else Port()
    if '--gap' in sys.argv:
        from boot20 import Client
        try:
            update(port, package)
        except OSError as exc:
            assert exc.args[0] == ('device status', 3, 4), exc
            client = Client(port)
            assert client.progress() == (0, 1)
            client.exchange(7, 0)
            assert client.progress() == (0, 0)
        else:
            raise AssertionError("accepted a missing block")
    else:
        update(port, package)
p.stdin.close()
# The fixture returns 1 if there was no bootable activation.
if p.wait() != int('--gap' in sys.argv):
    raise RuntimeError("image rejected")
print("PASS Python to Compact C++ to SingleSlot",sys.argv[2:])
