"""Create a private CA and a server certificate for a specified IP address."""
import argparse
from datetime import datetime, timedelta, timezone
import ipaddress
from pathlib import Path
from cryptography import x509
from cryptography.hazmat.primitives import hashes, serialization
from cryptography.hazmat.primitives.asymmetric import rsa
from cryptography.x509.oid import ExtendedKeyUsageOID, NameOID


def generate(directory, address, valid_days=2):
    if not 1 <= valid_days <= 3650:
        raise SystemExit("Choose a validity period between 1 and 3650 days.")
    directory.mkdir(parents=True, exist_ok=True)
    if any((directory / name).exists() for name in ("ca.pem", "server.pem", "server-key.pem")):
        raise SystemExit("Choose a new directory for a new certificate set.")
    now = datetime.now(timezone.utc)
    ca_key = rsa.generate_private_key(public_exponent=65537, key_size=2048)
    key = rsa.generate_private_key(public_exponent=65537, key_size=2048)
    ca = x509.Name([x509.NameAttribute(NameOID.COMMON_NAME, "Stack-chan HTTPS voice test CA")])
    leaf = x509.Name([x509.NameAttribute(NameOID.COMMON_NAME, str(address))])
    def certificate(name, public):
        return (x509.CertificateBuilder().subject_name(name).issuer_name(ca).public_key(public)
                .serial_number(x509.random_serial_number()).not_valid_before(now - timedelta(minutes=5))
                .not_valid_after(now + timedelta(days=valid_days))
                .add_extension(x509.SubjectKeyIdentifier.from_public_key(public), False))
    authority = (certificate(ca, ca_key.public_key()).add_extension(x509.BasicConstraints(True, 0), True)
                 .add_extension(x509.KeyUsage(False, False, False, False, False, True, True, None, None), True)
                 .sign(ca_key, hashes.SHA256()))
    cert = (certificate(leaf, key.public_key()).add_extension(x509.BasicConstraints(False, None), True)
            .add_extension(x509.SubjectAlternativeName([x509.IPAddress(address)]), False)
            .add_extension(x509.ExtendedKeyUsage([ExtendedKeyUsageOID.SERVER_AUTH]), False)
            .add_extension(x509.KeyUsage(True, False, True, False, False, False, False, None, None), True)
            .add_extension(x509.AuthorityKeyIdentifier.from_issuer_public_key(ca_key.public_key()), False)
            .sign(ca_key, hashes.SHA256()))
    (directory / "ca.pem").write_bytes(authority.public_bytes(serialization.Encoding.PEM))
    (directory / "server.pem").write_bytes(cert.public_bytes(serialization.Encoding.PEM))
    (directory / "server-key.pem").write_bytes(key.private_bytes(serialization.Encoding.PEM,
                                                serialization.PrivateFormat.PKCS8, serialization.NoEncryption()))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--directory", type=Path, required=True)
    parser.add_argument("--ip", type=ipaddress.ip_address, required=True)
    parser.add_argument("--valid-days",type=int,default=2)
    args = parser.parse_args()
    generate(args.directory, args.ip, args.valid_days)
