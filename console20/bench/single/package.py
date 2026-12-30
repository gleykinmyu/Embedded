"""Prepare a disposable bench pair or transfer an existing package."""
import argparse
from pathlib import Path
import hashlib
import struct

parser = argparse.ArgumentParser()
parser.add_argument('directory', type=Path)
parser.add_argument('--serial')
parser.add_argument('--uart',action='store_true',help='select ST-Link VCP by probe serial, 115200 8N1')
parser.add_argument('--legacy',action='store_true')
args = parser.parse_args()
if args.uart and (not args.serial or args.legacy):
    parser.error('--uart requires --serial and Compact')
root = args.directory
package = root / 'update.bin'
if not args.serial:
    from cryptography.hazmat.primitives.asymmetric import ec, utils
    from cryptography.hazmat.primitives import hashes, serialization
    app = (root/'app/bench.bin').read_bytes()
    sp, pc = struct.unpack_from('<II', app)
    if sp != 0x20020000 or not (pc & 1 and 8 <= pc-0x08020000 < len(app) <= 896*1024):
        raise ValueError('wrong application layout')
    key = ec.generate_private_key(ec.SECP256R1())
    pub = key.public_key()
    xy = pub.public_bytes(serialization.Encoding.X962, serialization.PublicFormat.UncompressedPoint)[1:]
    header = struct.pack('<5I',0x31544f42,407,0x08020000,len(app),1)+hashlib.sha256(app).digest()
    sig = key.sign(header,ec.ECDSA(hashes.SHA256()))
    pub.verify(sig,header,ec.ECDSA(hashes.SHA256()))
    r,s = utils.decode_dss_signature(sig)
    package.write_bytes(header+r.to_bytes(32,'big')+s.to_bytes(32,'big')+app)
    (root/'key.h').write_text('static const unsigned char public_key[] = {'+','.join(map(str,xy))+'};\n')
else:
    import serial
    from serial.tools import list_ports
    data = package.read_bytes()
    port, = [p.device for p in list_ports.comports() if p.serial_number == args.serial
             and (p.vid,p.pid)==(0x0483,0x3752 if args.uart else 0x5740)]
    with serial.Serial(port,115200,timeout=35 if args.legacy else 4,write_timeout=120) as stream:
        if not args.legacy:
            from compact import update
            update(stream,data)
            raise SystemExit(0)
        for request, expected in [(b'U',b'HEADER\n'),(data[:116],b'DATA\n'),(data[116:],b'OK\n')]:
            stream.write(request)
            result = stream.readline()
            if result != expected:
                raise RuntimeError(result)
        stream.write(b'G')
