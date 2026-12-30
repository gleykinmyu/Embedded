"""Sign an ESP-IDF app for EspOtaAB. Keep the private PEM off the device."""
import hashlib
import struct
from cryptography.hazmat.primitives import hashes, serialization as ser
from cryptography.hazmat.primitives.asymmetric import ec, utils


def keygen(private, public):
    key = ec.generate_private_key(ec.SECP256R1())
    with private.open("xb") as f:
        f.write(key.private_bytes(ser.Encoding.PEM, ser.PrivateFormat.PKCS8, ser.NoEncryption()))
    with public.open("xb") as f:
        f.write(key.public_key().public_bytes(ser.Encoding.X962, ser.PublicFormat.UncompressedPoint))


def metadata(private, image, family, profile):
    key = ser.load_pem_private_key(private.read_bytes(), None)
    if not isinstance(key, ec.EllipticCurvePrivateKey) or not isinstance(key.curve, ec.SECP256R1):
        raise ValueError("Expected P-256 signing key")
    header = struct.pack("<II", family, profile) + hashlib.sha256(image).digest()
    signature = key.sign(header + struct.pack("<I", len(image)), ec.ECDSA(hashes.SHA256()))
    return header + b"".join(v.to_bytes(32, "big") for v in utils.decode_dss_signature(signature))


def write_exchange_file(path, private, image, family, profile):
    """Create an EspOtaAB file without replacing an existing update."""
    header = metadata(private, image, family, profile)
    with path.open("xb") as f:
        f.write(header)
        f.write(image)
    return len(header) + len(image)
