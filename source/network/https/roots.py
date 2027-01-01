"""Generate static BearSSL trust anchors from the distribution CA store."""
from pathlib import Path
from cryptography import x509
from cryptography.hazmat.primitives import hashes, serialization
from cryptography.hazmat.primitives.asymmetric import rsa, ec

def array(name, data):
    print("static unsigned char",name,"[]={",",".join(map(str,data)),"};")

def number(value):
    return value.to_bytes((value.bit_length()+7)//8,"big")

roots = [
    ("X1", "96bcec06264976f37460779acf28c5a7cfe8a3c0aae11a8ffcee05c0bddf08c6"),
    ("X2", "69729b8e15a86efc177a57afb7171dfc64add28c2fca8cf1507e34453ccb1470")
]
for name, expected in roots:
    path=Path("/usr/share/ca-certificates/mozilla/ISRG_Root_"+name+".crt")
    cert=x509.load_pem_x509_certificate(path.read_bytes())
    if cert.fingerprint(hashes.SHA256()).hex()!=expected:
        raise SystemExit("Unexpected ISRG anchor")
    array(name,cert.subject.public_bytes())
    pub=cert.public_key()
    if name=="X1" and isinstance(pub,rsa.RSAPublicKey):
        array("modulus",number(pub.public_numbers().n))
        array("exponent",number(pub.public_numbers().e))
    elif name=="X2" and isinstance(pub,ec.EllipticCurvePublicKey) and pub.curve.name=="secp384r1":
        array("point",pub.public_bytes(serialization.Encoding.X962,serialization.PublicFormat.UncompressedPoint))
    else:
        raise SystemExit("Unsupported root type")
