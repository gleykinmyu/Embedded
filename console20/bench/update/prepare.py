"""Build a single-use signed test image. No signing key is kept."""
import hashlib
from pathlib import Path
import struct
import subprocess
import sys
import tempfile

from cryptography.hazmat.primitives import serialization, hashes
from cryptography.hazmat.primitives.asymmetric import utils, ec

out = Path(sys.argv[1])
app = Path(sys.argv[2])
out.mkdir(exist_ok=True, parents=True)
if hashlib.sha256(app.read_bytes()).hexdigest() != '464db4b18d3661966501b5868f940445b81599cec87018c24a2c47606014d8dc':
    raise ValueError('expected the tested v3.2 RAM image')


def tool(*args, reject=False):
    result = subprocess.run([sys.executable, '-m', 'imgtool.main', *args])
    if (result.returncode == 0) == reject:
        raise RuntimeError(args)


with tempfile.TemporaryDirectory() as tmp:
    key = Path(tmp) / 'trial.pem'
    tool('keygen', '-k', key, '-t', 'ecdsa-p256')
    pub = serialization.load_pem_private_key(key.read_bytes(), None).public_key()
    xy = pub.public_bytes(serialization.Encoding.X962, serialization.PublicFormat.UncompressedPoint)[1:]
    signed = out / 'signed.bin'
    tool('sign', '-k', key, '-v', '3.2.0+1', '-H', '512', '--pad-header', '-S', '65536',
         '--align', '4', '-L', '0x20000000', app, signed)
    tool('verify', '-k', key, signed)
    data = signed.read_bytes()
    end = 512 + app.stat().st_size
    assert data[512:end] == app.read_bytes()
    broken = out / 'damaged.bin'
    broken.write_bytes(data[:600] + bytes([data[600] ^ 1]) + data[601:])
    tool('verify', '-k', key, broken, reject=True)
    magic, size = struct.unpack_from('<HH', data, end)
    assert magic == 0x6907 and end+size == len(data)
    pos = end+4
    signatures = []
    while pos < len(data):
        tag, length = struct.unpack_from('<HH', data, pos)
        pos += 4
        if tag == 0x22:
            signatures.append(utils.decode_dss_signature(data[pos:pos+length]))
        pos += length
    (r, s), = signatures
    packet = data[:end] + r.to_bytes(32,'big') + s.to_bytes(32,'big')
    pub.verify(utils.encode_dss_signature(r,s), data[:end],
               ec.ECDSA(hashes.SHA256()))
    (out/'trial.bin').write_bytes(packet)
    (out/'trial.h').write_text(
        'static const unsigned char public_key[] = {' + ','.join(map(str,xy)) + '};\n'
        'static const unsigned char expected_header[] = {' + ','.join(map(str,data[:32])) + '};\n'
        f'enum {{ ImageSize = {end-512}, SignedSize = {end}, FrameSize = {len(packet)} }};\n')
    print('PASS imgtool and cryptography', len(packet), data[:32].hex())
