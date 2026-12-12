#!/usr/bin/env python3
"""Signs a firmware file so boards will accept it as an update.

  python tools/sign_update.py --new-key KEYFILE        make a key pair (prints the public key)
  python tools/sign_update.py KEYFILE IN.bin OUT.bin   write IN.bin plus its signature to OUT.bin

The key can also come from the UPDATE_SIGNING_KEY environment variable (the PEM text),
with KEYFILE given as "-". The signature is ECDSA P-256 over SHA-256 of the whole file,
DER encoded and padded with zeros to 512 bytes, then appended to the file.
"""
import os
import sys

from cryptography.hazmat.primitives import hashes, serialization
from cryptography.hazmat.primitives.asymmetric import ec

SIGNATURE_SIZE = 512


def load(keyfile):
    if keyfile == "-":
        pem = os.environ.get("UPDATE_SIGNING_KEY", "").encode()
        if not pem:
            sys.exit("UPDATE_SIGNING_KEY is not set")
    else:
        pem = open(keyfile, "rb").read()
    return serialization.load_pem_private_key(pem, password=None)


def main(args):
    if len(args) == 2 and args[0] == "--new-key":
        if os.path.exists(args[1]):
            sys.exit(args[1] + " already exists; refusing to overwrite it")
        key = ec.generate_private_key(ec.SECP256R1())
        open(args[1], "wb").write(key.private_bytes(
            serialization.Encoding.PEM, serialization.PrivateFormat.PKCS8,
            serialization.NoEncryption()))
        print(key.public_key().public_bytes(
            serialization.Encoding.PEM,
            serialization.PublicFormat.SubjectPublicKeyInfo).decode())
        return
    if len(args) != 3:
        sys.exit(__doc__)
    key = load(args[0])
    data = open(args[1], "rb").read()
    signature = key.sign(data, ec.ECDSA(hashes.SHA256()))
    assert len(signature) <= SIGNATURE_SIZE
    open(args[2], "wb").write(data + signature.ljust(SIGNATURE_SIZE, b"\0"))
    print("signed %s: %d bytes + %d byte signature" % (args[2], len(data), SIGNATURE_SIZE))


main(sys.argv[1:])
