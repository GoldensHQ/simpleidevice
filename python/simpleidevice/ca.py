"""Apple configuration-authority helpers (supervision keybag/certificate).

This mirrors pymobiledevice3's ``ca.create_keybag_file``: it writes a PEM
private key followed by a self-signed certificate. The certificate's public
key is what the caller embeds as a supervision host certificate in the cloud
configuration.
"""

from __future__ import annotations

from datetime import datetime, timedelta, timezone
from pathlib import Path

from cryptography import x509
from cryptography.hazmat.primitives import hashes, serialization
from cryptography.hazmat.primitives.asymmetric import rsa
from cryptography.hazmat.primitives.serialization import PrivateFormat
from cryptography.x509.oid import NameOID


def _make_cert(key: rsa.RSAPrivateKey, public_key, common_name: str | None = None) -> x509.Certificate:
    """Create a simple self-signed certificate for the given key."""
    attributes = [x509.NameAttribute(NameOID.COMMON_NAME, common_name)] if common_name else []
    subject = issuer = x509.Name(attributes)
    now = datetime.now(timezone.utc)
    return (
        x509.CertificateBuilder()
        .subject_name(subject)
        .issuer_name(issuer)
        .public_key(public_key)
        .serial_number(x509.random_serial_number())
        .not_valid_before(now - timedelta(minutes=1))
        .not_valid_after(now + timedelta(days=365 * 10))
        .sign(key, hashes.SHA256())
    )


def create_keybag_file(path, organization_name: str = "") -> None:
    """Write a supervision keybag (private key + self-signed cert) to ``path``.

    The file is PEM-encoded and contains the private key followed by the
    certificate, matching pymobiledevice3's ``create_keybag_file`` format.

    :param path: Destination file path (str or Path).
    :param organization_name: Common Name embedded in the certificate.
    """
    file = Path(path)
    private_key = rsa.generate_private_key(public_exponent=65537, key_size=2048)
    cert = _make_cert(private_key, private_key.public_key(), organization_name or None)
    file.write_bytes(
        private_key.private_bytes(
            encoding=serialization.Encoding.PEM,
            format=PrivateFormat.TraditionalOpenSSL,
            encryption_algorithm=serialization.NoEncryption(),
        )
        + cert.public_bytes(encoding=serialization.Encoding.PEM)
    )


__all__ = ["create_keybag_file"]
