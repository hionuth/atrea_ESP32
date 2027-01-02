# SPDX-License-Identifier: Apache-2.0
import datetime as dt
import ipaddress
import stat

import pytest
from cryptography import x509
from cryptography.hazmat.primitives import hashes, serialization
from cryptography.hazmat.primitives.asymmetric import ec
from cryptography.x509.oid import ExtendedKeyUsageOID, NameOID

import local_ca


def device_csr(ips=("10.0.0.20",), key=None):
    """A request like the controller's: CN and DNS atrea.local, plus its address."""
    key = key or ec.generate_private_key(ec.SECP256R1())
    san = [x509.DNSName("atrea.local")] + [x509.IPAddress(ipaddress.ip_address(i)) for i in ips]
    csr = (
        x509.CertificateSigningRequestBuilder()
        .subject_name(x509.Name([x509.NameAttribute(NameOID.COMMON_NAME, "atrea.local")]))
        .add_extension(x509.SubjectAlternativeName(san), critical=False)
        .sign(key, hashes.SHA256())
    )
    return csr, key


@pytest.fixture
def ca(tmp_path):
    return local_ca.init_ca(tmp_path / "ca")


def test_init_writes_a_constrained_ca_and_keeps_the_key_private(ca, tmp_path):
    assert isinstance(ca.key.curve, ec.SECP384R1)
    key_file = tmp_path / "ca" / "ca-key.pem"
    assert stat.S_IMODE(key_file.stat().st_mode) == 0o600
    assert (tmp_path / "ca" / "atrea-ca.cer").read_bytes() == ca.cert.public_bytes(
        serialization.Encoding.DER
    )
    basic = ca.cert.extensions.get_extension_for_class(x509.BasicConstraints)
    assert basic.critical
    assert basic.value.ca
    assert basic.value.path_length == 0
    nc = ca.cert.extensions.get_extension_for_class(x509.NameConstraints)
    assert nc.critical
    assert ca.permitted_dns == ["atrea.local"]
    ips = {str(n.value) for n in nc.value.permitted_subtrees if isinstance(n, x509.IPAddress)}
    assert ips == {"10.0.0.0/8", "172.16.0.0/12", "192.168.0.0/16", "100.64.0.0/10"}
    with pytest.raises(local_ca.CaError, match="already exists"):
        local_ca.init_ca(tmp_path / "ca")
    assert local_ca.load_ca(tmp_path / "ca").cert == ca.cert


def test_signed_certificate_serves_the_controller(ca):
    csr, key = device_csr()
    cert = local_ca.sign_csr(ca, csr, local_ca.Names(ips=[ipaddress.ip_address("100.101.102.103")]))
    cert.verify_directly_issued_by(ca.cert)
    assert cert.public_key().public_numbers() == key.public_key().public_numbers()
    san = cert.extensions.get_extension_for_class(x509.SubjectAlternativeName).value
    assert san.get_values_for_type(x509.DNSName) == ["atrea.local"]
    assert [str(i) for i in san.get_values_for_type(x509.IPAddress)] == [
        "10.0.0.20",
        "100.101.102.103",
    ]
    assert cert.extensions.get_extension_for_class(
        x509.ExtendedKeyUsage
    ).value == x509.ExtendedKeyUsage([ExtendedKeyUsageOID.SERVER_AUTH])
    assert not cert.extensions.get_extension_for_class(x509.BasicConstraints).value.ca
    lifetime = cert.not_valid_after_utc - cert.not_valid_before_utc
    assert lifetime <= dt.timedelta(days=825, minutes=5)  # Apple's limit


def test_refuses_names_outside_the_home_network(ca):
    csr, _ = device_csr(ips=("8.8.8.8",))
    with pytest.raises(local_ca.CaError, match="not a private address"):
        local_ca.sign_csr(ca, csr)
    csr, _ = device_csr()
    with pytest.raises(local_ca.CaError, match="outside this CA"):
        local_ca.sign_csr(ca, csr, local_ca.Names(dns=["www.example.com"]))


def test_csr_must_match_the_key_the_controller_serves(ca):
    csr, _ = device_csr()
    served = local_ca.sign_csr(ca, csr)
    assert local_ca.same_key(csr, served)
    other, _ = device_csr()
    assert not local_ca.same_key(other, served)


def test_recognises_certificates_from_this_ca(ca, tmp_path):
    csr, _ = device_csr()
    cert = local_ca.sign_csr(ca, csr)
    assert local_ca._issued_by(cert, ca)
    stranger = local_ca.init_ca(tmp_path / "other")
    assert not local_ca._issued_by(cert, stranger)


def test_fingerprint_format(ca):
    fp = local_ca.fingerprint(ca.cert)
    assert len(fp) == 95
    assert fp.count(":") == 31
    assert fp == fp.upper()


def test_cli_init_status_and_sign(tmp_path, capsys):
    d = tmp_path / "cli"
    assert local_ca.main(["--dir", str(d), "init"]) == 0
    assert local_ca.main(["--dir", str(d), "status"]) == 0
    assert "may certify: atrea.local" in capsys.readouterr().out
    csr, _ = device_csr()
    (tmp_path / "req.pem").write_bytes(csr.public_bytes(serialization.Encoding.PEM))
    out = tmp_path / "cert.pem"
    assert (
        local_ca.main(["--dir", str(d), "sign", str(tmp_path / "req.pem"), "--out", str(out)]) == 0
    )
    assert (
        x509.load_pem_x509_certificate(out.read_bytes()).subject.rfc4514_string()
        == "CN=atrea.local"
    )
    assert local_ca.main(["--dir", str(tmp_path / "none"), "status"]) == 1
    assert "no CA" in capsys.readouterr().err
