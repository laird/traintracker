#!/usr/bin/env python3
"""Write certs/x509_crt_bundle.bin: Mozilla's root CAs (via certifi) in the
ESP-IDF 4.4 certificate-bundle format, for WiFiClientSecure::setCACertBundle().

With the bundle, HTTPS to any public host verifies properly (MTA, MBTA,
NJ Transit, ...) without pinning particular CAs in the source.

Format (same as esp-idf/components/mbedtls/esp_crt_bundle/gen_crt_bundle.py):
    [count: u16 BE] then, sorted by DER subject:
    [subject_len: u16 BE][pubkey_len: u16 BE][DER subject][DER SubjectPublicKeyInfo]

Usage: pip install certifi cryptography && python3 tools/gen_ca_bundle.py
"""
import pathlib
import struct

import certifi
from cryptography import x509
from cryptography.hazmat.primitives.serialization import Encoding, PublicFormat

OUT = pathlib.Path(__file__).resolve().parent.parent / "certs" / "x509_crt_bundle.bin"


def main():
    pem = pathlib.Path(certifi.where()).read_bytes()
    certs = x509.load_pem_x509_certificates(pem)
    entries = []
    for c in certs:
        subject = c.subject.public_bytes()
        key = c.public_key().public_bytes(Encoding.DER, PublicFormat.SubjectPublicKeyInfo)
        entries.append((subject, key))
    entries.sort(key=lambda e: e[0])
    blob = bytearray(struct.pack(">H", len(entries)))
    for subject, key in entries:
        blob += struct.pack(">HH", len(subject), len(key)) + subject + key
    OUT.parent.mkdir(exist_ok=True)
    OUT.write_bytes(blob)
    print(f"wrote {OUT}: {len(entries)} roots, {len(blob)} bytes (certifi {certifi.__version__})")


if __name__ == "__main__":
    main()
