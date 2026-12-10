"""Generate the compiled Mozilla root CA snapshot."""
import argparse
import base64
from pathlib import Path
import re
import struct
import sys
from urllib.error import URLError
from urllib.request import urlopen


ROOTS_URL = "https://curl.se/ca/cacert.pem"
MAX_PEM = 512 * 1024
CERTIFICATE = rb"-----BEGIN CERTIFICATE-----\s+([A-Za-z0-9+/=\r\n]+)-----END CERTIFICATE-----"


def encode(pem):
    certs = [base64.b64decode(b"".join(body.split()), validate=True)
             for body in re.findall(CERTIFICATE, pem)]
    if not certs or len(certs) != pem.count(b"-----BEGIN CERTIFICATE-----"):
        raise ValueError("incomplete Mozilla CA bundle")
    if any(not 4 <= len(cert) <= 65535 or cert[0] != 0x30 for cert in certs):
        raise ValueError("invalid CA certificate")
    return b"".join(struct.pack(">H", len(cert)) + cert for cert in certs)


def header(der):
    if not der:
        raise ValueError("empty fallback CA bundle")
    lines = ["static const unsigned char fallback_ca[] = {"]
    for start in range(0, len(der), 16):
        lines.append("    " + ", ".join(f"0x{value:02x}" for value in der[start:start + 16]) + ",")
    lines.append("};\n")
    return "\n".join(lines)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path)
    source = parser.add_mutually_exclusive_group()
    source.add_argument("--pem", type=Path, help="encode a local PEM snapshot as binary DER")
    source.add_argument("--offline", action="store_true", help="use the checked-in DER snapshot")
    args = parser.parse_args()
    if args.pem:
        args.output.write_bytes(encode(args.pem.read_bytes()))
        return
    if not args.offline:
        try:
            with urlopen(ROOTS_URL, timeout=12) as response:
                pem = response.read(MAX_PEM + 1)
            if len(pem) > MAX_PEM:
                raise ValueError("Mozilla CA bundle is oversized")
            args.output.write_text(header(encode(pem)), encoding="ascii")
            return
        except (URLError, TimeoutError, ValueError) as error:
            print(f"Using the bundled Mozilla CA snapshot ({error})", file=sys.stderr)
    der = Path(__file__).with_name("rootca.der").read_bytes()
    args.output.write_text(header(der), encoding="ascii")


if __name__ == "__main__":
    main()
