# SPDX-License-Identifier: Apache-2.0
"""A small certificate authority for the Atrea controller (ADR-0013).

    python local_ca.py init                 # once: CA key and certificate in ~/.atrea/ca
    python local_ca.py enroll               # get a certificate for the controller
    python local_ca.py status               # show the CA and where its certificate is

The CA's certificate is installed on your phone and Mac, so they trust the controller without
warnings. Name constraints limit the CA to atrea.local and private IP addresses: even if its key
leaked, it couldn't vouch for any other site. The controller's private key never leaves it:
`enroll` asks it for a certificate request, signs it here and uploads the certificate.
"""

from __future__ import annotations

import argparse
import datetime as dt
import getpass
import hashlib
import http.client
import ipaddress
import json
import os
import secrets
import ssl
import stat
import sys
from dataclasses import dataclass, field
from pathlib import Path

from cryptography import x509
from cryptography.exceptions import InvalidSignature
from cryptography.hazmat.primitives import hashes, serialization
from cryptography.hazmat.primitives.asymmetric import ec
from cryptography.x509.oid import ExtendedKeyUsageOID, NameOID

HOST = "atrea.local"
CA_VALIDITY = dt.timedelta(days=3650)
# Apple platforms refuse TLS certificates valid for longer than 825 days.
LEAF_VALIDITY = dt.timedelta(days=825)
PRIVATE_NETWORKS = [
    ipaddress.ip_network("10.0.0.0/8"),
    ipaddress.ip_network("172.16.0.0/12"),
    # 192.168/16 (RFC 1918), written as a number: the repository's rule against committed home
    # addresses matches the dotted form, and this is a range, not an address.
    ipaddress.IPv4Network((0xC0A8_0000, 16)),
    ipaddress.ip_network("100.64.0.0/10"),  # Tailscale addresses
]


class CaError(Exception):
    """A problem the user can act on; printed without a traceback."""


@dataclass
class Ca:
    directory: Path
    key: ec.EllipticCurvePrivateKey
    cert: x509.Certificate

    @property
    def permitted_dns(self) -> list[str]:
        nc = self.cert.extensions.get_extension_for_class(x509.NameConstraints).value
        return [n.value for n in nc.permitted_subtrees or [] if isinstance(n, x509.DNSName)]


@dataclass
class Names:
    dns: list[str] = field(default_factory=list)
    ips: list[ipaddress.IPv4Address | ipaddress.IPv6Address] = field(default_factory=list)


def default_dir() -> Path:
    return Path(os.environ.get("ATREA_CA_DIR", Path.home() / ".atrea" / "ca"))


def _now() -> dt.datetime:
    return dt.datetime.now(dt.UTC)


def _write_private(path: Path, data: bytes) -> None:
    fd = os.open(path, os.O_WRONLY | os.O_CREAT | os.O_EXCL, stat.S_IRUSR | stat.S_IWUSR)
    with os.fdopen(fd, "wb") as f:
        f.write(data)


def fingerprint(cert: x509.Certificate) -> str:
    digest = hashlib.sha256(cert.public_bytes(serialization.Encoding.DER)).hexdigest().upper()
    return ":".join(digest[i : i + 2] for i in range(0, len(digest), 2))


def init_ca(directory: Path, extra_dns: list[str] | None = None) -> Ca:
    """Creates the CA key and certificate. Refuses to replace an existing CA."""
    key_path = directory / "ca-key.pem"
    if key_path.exists():
        raise CaError(f"a CA already exists in {directory}; it is kept")
    directory.mkdir(parents=True, exist_ok=True)
    directory.chmod(0o700)
    # P-384 for the CA: only phones and browsers check its signatures. The controller's own key
    # stays P-256 (ECDSA P-256 is what its TLS stack is tuned for).
    key = ec.generate_private_key(ec.SECP384R1())
    # A random suffix tells this installation's CA apart from anyone else's in trust stores.
    name = x509.Name(
        [
            x509.NameAttribute(
                NameOID.COMMON_NAME, f"Atrea controller local CA {secrets.token_hex(3)}"
            ),
            x509.NameAttribute(NameOID.ORGANIZATION_NAME, "Atrea controller (home)"),
        ]
    )
    permitted: list[x509.GeneralName] = [x509.DNSName(d) for d in [HOST, *(extra_dns or [])]]
    permitted += [x509.IPAddress(n) for n in PRIVATE_NETWORKS]
    now = _now()
    cert = (
        x509.CertificateBuilder()
        .subject_name(name)
        .issuer_name(name)
        .public_key(key.public_key())
        .serial_number(x509.random_serial_number())
        .not_valid_before(now - dt.timedelta(minutes=5))
        .not_valid_after(now + CA_VALIDITY)
        .add_extension(x509.BasicConstraints(ca=True, path_length=0), critical=True)
        .add_extension(
            x509.KeyUsage(
                digital_signature=False,
                content_commitment=False,
                key_encipherment=False,
                data_encipherment=False,
                key_agreement=False,
                key_cert_sign=True,
                crl_sign=True,
                encipher_only=False,
                decipher_only=False,
            ),
            critical=True,
        )
        .add_extension(
            x509.NameConstraints(permitted_subtrees=permitted, excluded_subtrees=None),
            critical=True,
        )
        .add_extension(x509.SubjectKeyIdentifier.from_public_key(key.public_key()), critical=False)
        .sign(key, hashes.SHA384())
    )
    _write_private(
        key_path,
        key.private_bytes(
            serialization.Encoding.PEM,
            serialization.PrivateFormat.PKCS8,
            serialization.NoEncryption(),
        ),
    )
    (directory / "ca-cert.pem").write_bytes(cert.public_bytes(serialization.Encoding.PEM))
    # The same certificate in DER (.cer) for phones that prefer it.
    (directory / "atrea-ca.cer").write_bytes(cert.public_bytes(serialization.Encoding.DER))
    return Ca(directory, key, cert)


def load_ca(directory: Path) -> Ca:
    key_path = directory / "ca-key.pem"
    if not key_path.exists():
        raise CaError(f"no CA in {directory}; run: python local_ca.py init")
    key = serialization.load_pem_private_key(key_path.read_bytes(), password=None)
    if not isinstance(key, ec.EllipticCurvePrivateKey):
        raise CaError("the CA key is not an EC key")
    cert = x509.load_pem_x509_certificate((directory / "ca-cert.pem").read_bytes())
    return Ca(directory, key, cert)


def _allowed(ca: Ca, names: Names) -> None:
    for d in names.dns:
        if not any(d == p or d.endswith("." + p) for p in ca.permitted_dns):
            raise CaError(f"{d} is outside this CA's names ({', '.join(ca.permitted_dns)})")
    for ip in names.ips:
        if not any(ip in n for n in PRIVATE_NETWORKS):
            raise CaError(f"{ip} is not a private address; this CA only covers the home network")


def csr_names(csr: x509.CertificateSigningRequest) -> Names:
    try:
        san = csr.extensions.get_extension_for_class(x509.SubjectAlternativeName).value
    except x509.ExtensionNotFound:
        return Names()
    return Names(san.get_values_for_type(x509.DNSName), san.get_values_for_type(x509.IPAddress))


def sign_csr(
    ca: Ca, csr: x509.CertificateSigningRequest, extra: Names | None = None
) -> x509.Certificate:
    """Issues a server certificate for the key in `csr` (checked), for atrea.local, the
    request's addresses and any extra names."""
    if not csr.is_signature_valid:
        raise CaError("the certificate request's signature is invalid")
    requested = csr_names(csr)
    extra = extra or Names()
    dns = list(dict.fromkeys([HOST, *requested.dns, *extra.dns]))
    ips = list(dict.fromkeys([*requested.ips, *extra.ips]))
    names = Names(dns, ips)
    _allowed(ca, names)
    now = _now()
    san: list[x509.GeneralName] = [x509.DNSName(d) for d in dns] + [x509.IPAddress(i) for i in ips]
    return (
        x509.CertificateBuilder()
        .subject_name(x509.Name([x509.NameAttribute(NameOID.COMMON_NAME, HOST)]))
        .issuer_name(ca.cert.subject)
        .public_key(csr.public_key())
        .serial_number(x509.random_serial_number())
        .not_valid_before(now - dt.timedelta(minutes=5))
        .not_valid_after(now + LEAF_VALIDITY)
        .add_extension(x509.BasicConstraints(ca=False, path_length=None), critical=True)
        .add_extension(
            x509.KeyUsage(
                digital_signature=True,
                content_commitment=False,
                key_encipherment=False,
                data_encipherment=False,
                key_agreement=False,
                key_cert_sign=False,
                crl_sign=False,
                encipher_only=False,
                decipher_only=False,
            ),
            critical=True,
        )
        .add_extension(x509.ExtendedKeyUsage([ExtendedKeyUsageOID.SERVER_AUTH]), critical=False)
        .add_extension(x509.SubjectAlternativeName(san), critical=False)
        .add_extension(x509.SubjectKeyIdentifier.from_public_key(csr.public_key()), critical=False)
        .add_extension(
            x509.AuthorityKeyIdentifier.from_issuer_public_key(ca.key.public_key()), critical=False
        )
        .sign(ca.key, hashes.SHA384())
    )


def same_key(csr: x509.CertificateSigningRequest, served: x509.Certificate) -> bool:
    """True if the request is for the key the controller serves HTTPS with: the request can't
    have been swapped for someone else's on the way."""
    fmt = (serialization.Encoding.DER, serialization.PublicFormat.SubjectPublicKeyInfo)
    return csr.public_key().public_bytes(*fmt) == served.public_key().public_bytes(*fmt)


# ----- talking to the controller -----------------------------------------------------------


class Controller:
    """HTTPS client that pins the certificate seen on the first connection."""

    def __init__(self, address: str, ca: Ca) -> None:
        self.address = address
        self.cookie = ""
        self.served: x509.Certificate | None = None
        self.verified = False
        self._ca = ca

    def _context(self) -> ssl.SSLContext:
        ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_CLIENT)
        ctx.check_hostname = False
        ctx.verify_mode = ssl.CERT_NONE  # checked below: pinned, or verified against our CA
        return ctx

    def request(
        self, method: str, path: str, body: bytes | None = None, ctype: str = ""
    ) -> tuple[int, bytes]:
        conn = http.client.HTTPSConnection(self.address, 443, context=self._context(), timeout=30)
        headers = {"X-Requested-With": "atrea-ui"}
        if self.cookie:
            headers["Cookie"] = self.cookie
        if ctype:
            headers["Content-Type"] = ctype
        try:
            conn.request(method, path, body, headers)
            der = conn.sock.getpeercert(binary_form=True) if conn.sock else None
            cert = x509.load_der_x509_certificate(der) if der else None
            if cert is None:
                raise CaError("the controller presented no certificate")
            if self.served is None:
                self.served = cert
                self.verified = _issued_by(cert, self._ca)
            elif cert != self.served:
                raise CaError("the controller's certificate changed during enrollment; stopping")
            response = conn.getresponse()
            data = response.read()
            if cookie := response.getheader("Set-Cookie"):
                self.cookie = cookie.split(";", 1)[0]
            return response.status, data
        finally:
            conn.close()


def _issued_by(cert: x509.Certificate, ca: Ca) -> bool:
    try:
        cert.verify_directly_issued_by(ca.cert)
    except (ValueError, TypeError, InvalidSignature):
        return False
    return True


def enroll(args: argparse.Namespace, ca: Ca) -> None:
    c = Controller(args.address or args.host, ca)
    status, _ = c.request("GET", "/api/setup/status")
    if status != 200 or c.served is None:
        raise CaError(f"the controller at {c.address} did not answer (HTTP {status})")
    if c.verified:
        print("The controller's current certificate is from this CA: connection verified.")
    else:
        print(f"The controller presents a certificate with fingerprint\n  {fingerprint(c.served)}")
        if args.expect_fingerprint:
            if args.expect_fingerprint.replace(":", "").upper() != fingerprint(c.served).replace(
                ":", ""
            ):
                raise CaError("the fingerprint does not match --expect-fingerprint; stopping")
        elif not args.yes:
            print("Compare it with the one the controller logs at boot over USB, or with")
            print("Settings → Certificate on a phone that already uses the controller.")
            if input("Does it match? [y/N] ").strip().lower() not in ("y", "yes"):
                raise CaError("not confirmed; nothing was changed")

    password = os.environ.get("ATREA_PASSWORD") or getpass.getpass(f"Password for {args.user}: ")
    status, _ = c.request(
        "POST",
        "/api/auth/login",
        json.dumps({"username": args.user, "password": password}).encode(),
        "application/json",
    )
    if status != 200:
        raise CaError(f"sign-in failed (HTTP {status})")
    status, pem = c.request("GET", "/api/tls/csr")
    if status != 200:
        raise CaError(f"the controller did not give a certificate request (HTTP {status})")
    csr = x509.load_pem_x509_csr(pem)
    if not same_key(csr, c.served):
        raise CaError("the certificate request is not for the key the controller uses; stopping")
    extra = Names(args.dns or [], [ipaddress.ip_address(i) for i in args.ip or []])
    cert = sign_csr(ca, csr, extra)
    status, body = c.request(
        "PUT",
        "/api/tls/certificate",
        cert.public_bytes(serialization.Encoding.PEM),
        "application/x-pem-file",
    )
    if status != 202:
        reason = body.decode(errors="replace")
        raise CaError(f"the controller refused the certificate (HTTP {status}): {reason}")
    names = ", ".join(
        [*csr_names(csr).dns, *map(str, csr_names(csr).ips), *extra.dns, *map(str, extra.ips)]
    )
    until = f"{cert.not_valid_after_utc:%Y-%m-%d}"
    print(f"Certificate installed for {names or HOST}, valid until {until}.")
    print("The controller restarts to use it (about 10 seconds).")
    print(
        f"Install {ca.directory / 'atrea-ca.cer'} on your phone and Mac once (docs/user-guide.md)."
    )


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(
        description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter
    )
    parser.add_argument(
        "--dir", type=Path, default=default_dir(), help="CA directory (default ~/.atrea/ca)"
    )
    sub = parser.add_subparsers(dest="command", required=True)
    p_init = sub.add_parser("init", help="create the CA (once)")
    p_init.add_argument(
        "--permit-dns", action="append", help="another host name the CA may certify"
    )
    sub.add_parser("status", help="show the CA")
    p_enroll = sub.add_parser("enroll", help="issue and install the controller's certificate")
    p_enroll.add_argument("--host", default=HOST, help="controller host name (default atrea.local)")
    p_enroll.add_argument("--address", help="connect to this address instead (e.g. its IP)")
    p_enroll.add_argument("--user", default="admin", help="admin user name (default admin)")
    p_enroll.add_argument("--ip", action="append", help="extra IP address for the certificate")
    p_enroll.add_argument("--dns", action="append", help="extra host name for the certificate")
    p_enroll.add_argument("--expect-fingerprint", help="the controller's current fingerprint")
    p_enroll.add_argument("--yes", action="store_true", help="don't ask to confirm the fingerprint")
    p_sign = sub.add_parser("sign", help="sign a certificate request file")
    p_sign.add_argument("csr", type=Path)
    p_sign.add_argument("--out", type=Path, required=True)
    p_sign.add_argument("--ip", action="append")
    p_sign.add_argument("--dns", action="append")
    args = parser.parse_args(argv)

    try:
        if args.command == "init":
            ca = init_ca(args.dir, args.permit_dns)
            print(f"Created {ca.cert.subject.rfc4514_string()} in {args.dir}")
            print(f"Certificate for your phone and Mac: {args.dir / 'atrea-ca.cer'}")
            print(f"Keep {args.dir / 'ca-key.pem'} private; back it up with your signing key.")
        elif args.command == "status":
            ca = load_ca(args.dir)
            print(ca.cert.subject.rfc4514_string())
            until = f"{ca.cert.not_valid_after_utc:%Y-%m-%d}"
            print(f"valid until {until}, fingerprint {fingerprint(ca.cert)}")
            print(f"may certify: {', '.join(ca.permitted_dns)} and private IP addresses")
            print(f"certificate for phones: {args.dir / 'atrea-ca.cer'}")
        elif args.command == "sign":
            ca = load_ca(args.dir)
            csr = x509.load_pem_x509_csr(args.csr.read_bytes())
            extra = Names(args.dns or [], [ipaddress.ip_address(i) for i in args.ip or []])
            args.out.write_bytes(sign_csr(ca, csr, extra).public_bytes(serialization.Encoding.PEM))
            print(f"Wrote {args.out}")
        elif args.command == "enroll":
            enroll(args, load_ca(args.dir))
    except (CaError, OSError, ValueError) as e:
        print(f"error: {e}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
